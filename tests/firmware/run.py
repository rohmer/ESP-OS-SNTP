"""Real SDK SNTP contracts through a loopback-only emulated Ethernet wire.

No SLIRP/NAT, DNS, TAP, physical interfaces, Internet or host UDP/123 binding
is used. A localhost UDP socket transports Ethernet frames; the peer inside
that isolated wire serves actual IPv4/UDP/123 NTP replies to native lwIP SNTP.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import queue
import re
import socket
import struct
import subprocess
import sys
import threading
import time

PEER_IP = socket.inet_aton("10.0.2.2")
PEER_MAC = bytes.fromhex("020000000202")
PEER_UTC = 1800000000


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack("!" + "H" * (len(data) // 2), data))
    while total >> 16:
        total = (total & 65535) + (total >> 16)
    return (~total) & 65535


class Peer:
    def __init__(self, build):
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.socket.settimeout(.05)
        self.port = self.socket.getsockname()[1]
        self.phase = "none"
        self.events = []
        self.error = None
        self.stop = threading.Event()
        self.capture = (build / "wire.pcap").open("wb")
        self.capture.write(struct.pack("<IHHIIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        self.thread = threading.Thread(target=self.run, daemon=True)

    def record(self, packet):
        now = time.time()
        self.capture.write(struct.pack("<IIII", int(now), int(now % 1 * 1e6), len(packet), len(packet)) + packet)

    def reply(self, frame):
        if len(frame) < 42:
            return None
        guest_mac, ether_type = frame[6:12], frame[12:14]
        if ether_type == b"\x08\x06":
            arp = frame[14:42]
            if arp[:8] == b"\0\1\x08\0\x06\x04\0\1" and arp[24:28] == PEER_IP:
                self.events.append({"kind": "arp", "phase": self.phase})
                return (guest_mac + PEER_MAC + b"\x08\x06" + b"\0\1\x08\0\x06\x04\0\2" +
                        PEER_MAC + PEER_IP + arp[8:18])
            return None
        if ether_type != b"\x08\0":
            return None
        ip = frame[14:]
        header_size = (ip[0] & 15) * 4
        if ip[0] >> 4 != 4 or header_size < 20 or ip[9] != 17 or ip[16:20] != PEER_IP:
            return None
        udp = ip[header_size:]
        source_port, destination_port, size, _ = struct.unpack("!HHHH", udp[:8])
        if destination_port != 123:
            return None
        request = udp[8:size]
        event = {"kind": "ntp", "phase": self.phase, "source_port": source_port,
                 "destination_port": destination_port, "request_bytes": len(request), "request_hex": request.hex()}
        self.events.append(event)
        if len(request) != 48 or request[0] & 7 != 3:
            raise ValueError("Native SDK did not send a 48-byte NTP client request")
        if self.phase in ("silent", "cancel", "offline", "none"):
            event["response"] = "dropped"
            return None
        if self.phase == "invalid":
            payload = b"invalid-ntp!"
            event["response"] = "invalid-length"
        else:
            response = bytearray(48)
            response[:4] = bytes((0x24, 2, 6, 0xEC))
            response[12:16] = b"LOCL"
            timestamp = struct.pack("!II", PEER_UTC + 2208988800, 0)
            response[16:24] = timestamp
            response[24:32] = request[40:48]
            response[32:40] = timestamp
            response[40:48] = timestamp
            payload = bytes(response)
            event["response"] = "valid"
            event["reply_utc"] = PEER_UTC
        transport = struct.pack("!HHHH", 123, source_port, 8 + len(payload), 0) + payload
        header = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(transport), 1, 0, 64, 17, 0, PEER_IP, ip[12:16])
        header = header[:10] + struct.pack("!H", checksum(header)) + header[12:]
        return guest_mac + PEER_MAC + b"\x08\0" + header + transport

    def run(self):
        try:
            while not self.stop.is_set():
                try:
                    frame, address = self.socket.recvfrom(65535)
                except socket.timeout:
                    continue
                if address[0] != "127.0.0.1":
                    continue
                self.record(frame)
                response = self.reply(frame)
                if response is not None:
                    response = response.ljust(60, b"\0")
                    self.record(response)
                    self.socket.sendto(response, address)
        except Exception as error:
            self.error = repr(error)

    def close(self):
        self.stop.set()
        self.thread.join(timeout=2)
        self.socket.close()
        self.capture.close()


def emulate(espos, build, timeout):
    qemu_helper = load(espos / "tools/qemu/run.py", "sntp_qemu_helper")
    flash, efuse = qemu_helper.make_flash(build, build, False)
    runtime = espos / "tools/qemu/windows-x64/qemu"
    qemu = runtime / "bin/qemu-system-xtensa.exe"
    peer = Peer(build)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as reservation:
        reservation.bind(("127.0.0.1", 0))
        local_port = reservation.getsockname()[1]
    command = [str(qemu), "-L", str(runtime / "share/qemu"), "-M", "esp32s3", "-m", "32M",
        "-drive", f"file={flash},if=mtd,format=raw", "-drive", f"file={efuse},if=none,format=raw,id=efuse",
        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
        "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
        "-nic", f"socket,model=open_eth,mac=52:54:00:12:34:56,udp=127.0.0.1:{peer.port},localaddr=127.0.0.1:{local_port}",
        "-display", "none", "-monitor", "none", "-serial", "stdio"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
    pending = queue.Queue()
    def receive():
        for line in iter(process.stdout.readline, b""):
            pending.put(line)
        pending.put(None)
    reader = threading.Thread(target=receive, daemon=True)
    reader.start(); peer.thread.start()
    lines = []; completed = False
    deadline = time.monotonic() + timeout
    try:
        while time.monotonic() < deadline:
            if peer.error:
                raise RuntimeError(peer.error)
            try:
                line = pending.get(timeout=.05)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            text = line.decode("utf-8", errors="replace")
            if "SNTP_WIRE_PHASE: " in text:
                peer.phase = text.split("SNTP_WIRE_PHASE: ", 1)[1].strip()
            if "SNTP_WIRE_" in text:
                print(text.rstrip(), flush=True)
            if b"SNTP_WIRE_FIRMWARE_DONE" in line:
                completed = True; break
            if any(marker in line for marker in (b"assert failed", b"Guru Meditation", b"abort() was called", b"stack overflow")):
                break
    finally:
        qemu_helper.stop_process(process)
        reader.join(timeout=2)
        while not pending.empty():
            line = pending.get_nowait()
            if line is not None:
                lines.append(line)
        process.stdout.close(); peer.close()
        (build / "qemu.log").write_bytes(b"".join(lines))
        (build / "wire-events.json").write_text(json.dumps(peer.events, indent=2) + "\n", encoding="utf-8")
    if not completed or peer.error:
        raise RuntimeError((peer.error or "Firmware contract did not finish") + "\n" + (build / "qemu.log").read_text(errors="replace")[-18000:])
    for phase in ("valid", "valid-manual", "invalid", "silent", "valid-reconnect", "cancel"):
        assert any(e["kind"] == "ntp" and e["phase"] == phase for e in peer.events), phase
    return {"local_wire_only": True, "internet_pool_tested": False, "peer_utc": PEER_UTC,
            "owned_process_stopped": process.poll() is not None, "events": peer.events,
            "uart_sha256": sha(build / "qemu.log"), "pcap_sha256": sha(build / "wire.pcap")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("wire", "p4", "managed"), default="wire")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--timeout", type=float, default=60)
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--rebuild", action="store_true", help="Rebuild existing CMake tree without explicit reconfigure")
    args = parser.parse_args()
    fixture = Path(__file__).resolve().parent
    espos = fixture.parents[3]
    build = (args.build_dir or espos.parent / "build" / ("sntp-sdk-" + args.mode)).resolve()
    build.mkdir(parents=True, exist_ok=True)
    managed = args.mode == "managed"
    target = "esp32p4" if args.mode == "p4" else "esp32s3"
    startup = load(espos / "tests/startup/run_firmware.py", "sntp_sdk_lock")
    if not args.no_build:
        with startup.sdk_build_lock(espos.parent / "build/.startup-sdk.lock"):
            if not args.rebuild:
                project = build / "project" if managed else fixture
                project.mkdir(parents=True, exist_ok=True)
                if managed:
                    (project / "CMakeLists.txt").write_text('cmake_minimum_required(VERSION 3.22)\nif(FALSE)\n project(ESPOS)\nendif()\n'
                        f'list(APPEND EXTRA_COMPONENT_DIRS "{espos.as_posix()}/components" "{espos.as_posix()}/main")\n'
                        f'include("{espos.as_posix()}/CMakeLists.txt")\n', encoding="utf-8")
                hook = build / "sdk-test-project.cmake"
                hook.write_text('if(COMMAND idf_build_set_property)\n'
                    f' idf_build_set_property(DEPENDENCIES_LOCK "{build.as_posix()}/dependencies.lock")\nendif()\n', encoding="utf-8")
                defaults = [fixture / "sdkconfig.defaults"]
                if target == "esp32s3" and not managed:
                    defaults.append(fixture / "sdkconfig.defaults.esp32s3")
                command = [sys.executable, str(Path(os.environ["IDF_PATH"]) / "tools/idf.py"), "-C", str(project), "-B", str(build),
                    "-DIDF_TARGET=" + target, "-DSDKCONFIG=" + str(build / "sdkconfig"),
                    "-DSDKCONFIG_DEFAULTS=" + ";".join(str(path) for path in defaults),
                    "-DCMAKE_PROJECT_" + ("ESPOS" if managed else "espos_sntp_contract") + "_INCLUDE=" + str(hook)]
                if managed:
                    command.append("-DESPOS_CONFIG=" + str(fixture / "managed-minimal.yaml"))
                subprocess.run(command + ["reconfigure"], check=True)
            subprocess.run(["cmake", "--build", str(build), "--parallel", str(args.jobs)], check=True)
    binary = build / ("ESPOS.bin" if managed else "espos_sntp_contract.bin")
    config = (build / "sdkconfig").read_text(encoding="utf-8")
    sources = [*sorted((fixture.parent.parent / "include").rglob("*.h")), *sorted((fixture.parent.parent / "src").glob("*.cpp")),
               *sorted((fixture.parent.parent / "src").glob("*.h")), fixture.parent.parent / "CMakeLists.txt",
               fixture / "main/main.cpp", fixture / "main/CMakeLists.txt", fixture / "CMakeLists.txt", fixture / "run.py",
               fixture / "sdkconfig.defaults", fixture / "sdkconfig.defaults.esp32s3",
               espos / "examples/sntp/manual_sync.cpp", espos / "examples/sntp/daily_sync.cpp", espos / "examples/sntp/Examples.h",
               espos / "components/task_scheduler/TaskScheduler.cpp", espos / "components/cron_scheduler/src/CronScheduler.cpp",
               espos / "components/cron_scheduler/src/CronSchedule.cpp"]
    if managed:
        sources += [espos / "CMakeLists.txt", espos / "main/CMakeLists.txt", espos / "tools/python/espos_config.py",
                    espos / "main/OOBE_AP.cpp", espos / "main/WifiStartup.h", fixture / "managed-minimal.yaml"]
        sources += sorted((espos / "main").glob("Startup*.*"))
    report = {"mode": args.mode, "target": target, "sdk": "ESP-IDF 6.1.0", "binary_bytes": binary.stat().st_size,
        "binary_sha256": sha(binary), "sdkconfig_sha256": sha(build / "sdkconfig"),
        "main_stack_bytes": int(re.search(r"^CONFIG_ESP_MAIN_TASK_STACK_SIZE=(\d+)$", config, re.MULTILINE)[1]),
        "sources_sha256": {p.relative_to(espos).as_posix(): sha(p) for p in sources}, "physical_board_tested": False}
    network_root = espos / "third_party/wifi/components" if managed else Path(os.environ["IDF_PATH"]) / "components"
    report["native_network_source_sha256"] = {
        str(path): sha(path) for path in (network_root / "esp_netif/include/esp_netif_sntp.h",
            network_root / "esp_netif/lwip/esp_netif_sntp.c", network_root / "lwip/lwip/src/apps/sntp/sntp.c")}
    if args.mode == "wire":
        report["qemu"] = emulate(espos, build, args.timeout)
    (build / "validation.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("SNTP_SDK_VERIFIED", args.mode, target, "bytes=" + str(report["binary_bytes"]), flush=True)


if __name__ == "__main__":
    main()
