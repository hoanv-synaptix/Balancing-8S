#!/usr/bin/env python3
"""
BMS Serial Link - Automation Test Script
=========================================
Test toàn bộ giao thức Binary Protocol giữa ESP32 và STM32.

Cài đặt: pip install pyserial

Sử dụng:
    python test_bms_serial_link.py COM19
    python test_bms_serial_link.py COM19 --baud 115200 --verbose
"""

import sys
import serial
import time
import argparse
import struct

# Fix encoding for Windows console
if hasattr(sys.stdout, 'reconfigure'):
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')

# =====================================================================
# Protocol Constants
# =====================================================================
HEADER_1 = 0xAA
HEADER_2 = 0xBB

CMD_GET_VOLTAGES = 0x10
CMD_GET_TEMPS    = 0x11
CMD_GET_IR       = 0x12
CMD_GET_STATUS   = 0x13
CMD_GET_CONFIG   = 0x14
CMD_SET_CONFIG   = 0x20

OTA_TRIGGER = 0x55  # Dùng để kiểm thử riêng (CẢNH BÁO: sẽ reset mạch!)

# Expected payload sizes
EXPECTED_SIZES = {
    CMD_GET_VOLTAGES: 18,  # 8x uint16 voltages + uint16 pack
    CMD_GET_TEMPS:    18,  # 8x int16 temps + int16 board_temp
    CMD_GET_IR:       16,  # 8x uint16 resistance
    CMD_GET_STATUS:    6,  # state, cell, dcdc_current, dcdc_voltage
    CMD_GET_CONFIG:   20,  # config struct
    CMD_SET_CONFIG:   20,  # ack with same payload
}

# =====================================================================
# Frame Builder & Parser
# =====================================================================
def build_frame(cmd, payload=b''):
    """Đóng gói một frame gửi xuống STM32."""
    length = len(payload)
    checksum = length ^ cmd
    for b in payload:
        checksum ^= b
    frame = bytes([HEADER_1, HEADER_2, length, cmd]) + payload + bytes([checksum])
    return frame


def parse_frame(data, verbose=False):
    """Phân giải frame nhận từ STM32. Trả về (cmd, payload) hoặc None."""
    for i in range(len(data) - 4):
        if data[i] == HEADER_1 and data[i+1] == HEADER_2:
            length = data[i+2]
            cmd    = data[i+3]
            if i + 4 + length + 1 > len(data):
                if verbose:
                    print(f"  [PARSE] Chưa đủ dữ liệu: cần {4 + length + 1} bytes, có {len(data) - i}")
                return None
            payload  = data[i+4 : i+4+length]
            checksum = data[i+4+length]

            expected = length ^ cmd
            for b in payload:
                expected ^= b

            if checksum != expected:
                if verbose:
                    print(f"  [PARSE] Sai checksum: got 0x{checksum:02X}, expected 0x{expected:02X}")
                return None
            return (cmd, bytes(payload))
    return None


# =====================================================================
# Serial Communication Helper
# =====================================================================
def send_and_receive(ser, cmd, payload=b'', timeout=2.0, verbose=False):
    """Gửi lệnh và đợi phản hồi đúng cmd. Trả về (success, cmd, payload)."""
    frame = build_frame(cmd, payload)
    if verbose:
        print(f"  TX: {frame.hex(' ')}")

    # Drain bất kỳ byte thừa nào từ lần trước
    time.sleep(0.05)
    ser.reset_input_buffer()

    ser.write(frame)

    deadline = time.time() + timeout
    buf = b''
    while time.time() < deadline:
        chunk = ser.read(64)
        if chunk:
            buf += chunk
            if verbose:
                print(f"  RX raw: {buf.hex(' ')}")
            result = parse_frame(buf, verbose)
            if result:
                rcmd, rpayload = result
                if rcmd != cmd:
                    # Nhận nhầm frame của lệnh khác, bỏ qua và đọc tiếp
                    if verbose:
                        print(f"  [SKIP] Got CMD=0x{rcmd:02X}, expected 0x{cmd:02X}, skipping...")
                    # Tìm và bỏ qua frame đó trong buf
                    for i in range(len(buf) - 4):
                        if buf[i] == HEADER_1 and buf[i+1] == HEADER_2:
                            frame_len = buf[i+2]
                            end = i + 4 + frame_len + 1
                            if end <= len(buf):
                                buf = buf[end:]
                                break
                    continue
                return (True, rcmd, rpayload)
        time.sleep(0.01)
    return (False, None, None)


# =====================================================================
# Individual Tests
# =====================================================================
class TestResult:
    def __init__(self):
        self.passed = 0
        self.failed = 0
        self.results = []

    def record(self, name, passed, detail=''):
        icon = '✓' if passed else '✗'
        self.results.append((icon, name, detail))
        if passed:
            self.passed += 1
        else:
            self.failed += 1

    def print_summary(self):
        print("\n" + "="*60)
        print("SUMMARY")
        print("="*60)
        for icon, name, detail in self.results:
            line = f"  [{icon}] {name}"
            if detail:
                line += f"  → {detail}"
            print(line)
        print("-"*60)
        print(f"  Passed: {self.passed}  |  Failed: {self.failed}  |  Total: {self.passed + self.failed}")
        print("="*60)


def test_get_voltages(ser, tr, verbose):
    print("\n[0x10] GET_VOLTAGES")
    ok, cmd, payload = send_and_receive(ser, CMD_GET_VOLTAGES, verbose=verbose)
    if not ok:
        tr.record("GET_VOLTAGES: phản hồi", False, "Timeout - không nhận được phản hồi")
        return
    if cmd != CMD_GET_VOLTAGES:
        tr.record("GET_VOLTAGES: mã lệnh", False, f"Nhận CMD=0x{cmd:02X}, mong 0x{CMD_GET_VOLTAGES:02X}")
        return
    if len(payload) != EXPECTED_SIZES[CMD_GET_VOLTAGES]:
        tr.record("GET_VOLTAGES: kích thước payload", False, f"Nhận {len(payload)} bytes, mong {EXPECTED_SIZES[CMD_GET_VOLTAGES]}")
        return

    voltages = struct.unpack('<8H', payload[:16])
    pack_v   = struct.unpack('<H', payload[16:18])[0]
    tr.record("GET_VOLTAGES: phản hồi", True, f"pack={pack_v}mV, cells={list(voltages)}")

    # Kiểm tra dải hợp lệ (0 đến 5000mV cho cell Li-ion)
    for i, v in enumerate(voltages):
        if not (0 <= v <= 5000):
            tr.record(f"GET_VOLTAGES: cell[{i}] dải hợp lệ", False, f"{v}mV ngoài dải [0..5000]")
            return
    tr.record("GET_VOLTAGES: dải điện áp cell", True, "Tất cả trong dải 0..5000mV")


def test_get_temps(ser, tr, verbose):
    print("\n[0x11] GET_TEMPS")
    ok, cmd, payload = send_and_receive(ser, CMD_GET_TEMPS, verbose=verbose)
    if not ok:
        tr.record("GET_TEMPS: phản hồi", False, "Timeout")
        return
    if len(payload) != EXPECTED_SIZES[CMD_GET_TEMPS]:
        tr.record("GET_TEMPS: kích thước payload", False, f"Nhận {len(payload)} bytes")
        return

    temps     = struct.unpack('<8h', payload[:16])
    board_t   = struct.unpack('<h', payload[16:18])[0]
    temps_c   = [t / 10.0 for t in temps]
    board_t_c = board_t / 10.0
    tr.record("GET_TEMPS: phản hồi", True, f"board={board_t_c:.1f}°C, cells={[f'{t:.1f}' for t in temps_c]}")

    # Nhiệt độ hợp lệ từ -40 đến 150°C (tính x10: -400 đến 1500)
    for i, t in enumerate(temps):
        if not (-400 <= t <= 1500):
            tr.record(f"GET_TEMPS: cell[{i}] dải hợp lệ", False, f"{t/10:.1f}°C ngoài dải")
            return
    tr.record("GET_TEMPS: dải nhiệt độ", True, "Tất cả trong dải -40..150°C")


def test_get_ir(ser, tr, verbose):
    print("\n[0x12] GET_IR")
    ok, cmd, payload = send_and_receive(ser, CMD_GET_IR, verbose=verbose)
    if not ok:
        tr.record("GET_IR: phản hồi", False, "Timeout")
        return
    if len(payload) != EXPECTED_SIZES[CMD_GET_IR]:
        tr.record("GET_IR: kích thước payload", False, f"Nhận {len(payload)} bytes")
        return

    resistances = struct.unpack('<8H', payload)
    tr.record("GET_IR: phản hồi", True, f"mohm={list(resistances)}")


def test_get_status(ser, tr, verbose):
    print("\n[0x13] GET_STATUS")
    ok, cmd, payload = send_and_receive(ser, CMD_GET_STATUS, verbose=verbose)
    if not ok:
        tr.record("GET_STATUS: phản hồi", False, "Timeout")
        return
    if len(payload) != EXPECTED_SIZES[CMD_GET_STATUS]:
        tr.record("GET_STATUS: kích thước payload", False, f"Nhận {len(payload)} bytes")
        return

    state, active_cell = struct.unpack('<BB', payload[:2])
    dcdc_current_ma    = struct.unpack('<h', payload[2:4])[0]
    dcdc_voltage_mv    = struct.unpack('<H', payload[4:6])[0]

    STATE_NAMES = {
        0: "MEAS_IDLE",
        14: "BAL_ANSW_HIGH",
        15: "BAL_ANSW_POST_DELAY",
        16: "BAL_RUN",
    }
    state_name = STATE_NAMES.get(state, f"STATE_{state}")
    tr.record("GET_STATUS: phản hồi", True,
              f"state={state_name}, cell={active_cell+1}, "
              f"dcdc_i={dcdc_current_ma}mA, dcdc_v={dcdc_voltage_mv}mV")


def test_get_config(ser, tr, verbose):
    print("\n[0x14] GET_CONFIG")
    ok, cmd, payload = send_and_receive(ser, CMD_GET_CONFIG, verbose=verbose)
    if not ok:
        tr.record("GET_CONFIG: phản hồi", False, "Timeout")
        return None
    if len(payload) != EXPECTED_SIZES[CMD_GET_CONFIG]:
        tr.record("GET_CONFIG: kích thước payload", False, f"Nhận {len(payload)} bytes")
        return None

    delta_cv, cur_ca, temp_c = struct.unpack('<HHH', payload[0:6])
    bal_time, relax_time     = struct.unpack('<LL', payload[6:14])
    set_v, set_ovp, set_ocp  = struct.unpack('<HHH', payload[14:20])

    tr.record("GET_CONFIG: phản hồi", True,
              f"ΔV={delta_cv*10}mV, I={cur_ca*10}mA, T_max={temp_c}°C, "
              f"bal={bal_time}ms, relax={relax_time}ms, "
              f"Vset={set_v}mV, OVP={set_ovp}mV, OCP={set_ocp}mA")
    return payload  # Trả về để test SET_CONFIG sau


def test_set_config(ser, tr, verbose, original_payload):
    """Ghi lại đúng cấu hình đang có (không đổi giá trị) và kiểm tra ACK."""
    print("\n[0x20] SET_CONFIG (echo-back test)")
    if original_payload is None:
        tr.record("SET_CONFIG: bỏ qua", False, "Không có config gốc để test")
        return

    ok, cmd, payload = send_and_receive(ser, CMD_SET_CONFIG, original_payload, verbose=verbose)
    if not ok:
        tr.record("SET_CONFIG: ACK phản hồi", False, "Timeout")
        return
    if len(payload) != 20:
        tr.record("SET_CONFIG: kích thước ACK", False, f"Nhận {len(payload)} bytes")
        return
    if payload == original_payload:
        tr.record("SET_CONFIG: ACK khớp payload gốc", True, "STM32 xác nhận đúng config")
    else:
        tr.record("SET_CONFIG: ACK khớp payload gốc", False,
                  f"Payload ACK khác: {payload.hex()} vs {original_payload.hex()}")


def test_checksum_rejection(ser, tr, verbose):
    """Gửi frame có sai checksum, STM32 phải im lặng (không trả lời)."""
    print("\n[CHK] CHECKSUM REJECTION")
    frame = build_frame(CMD_GET_STATUS)
    # Sửa checksum (byte cuối) thành giá trị sai
    bad_frame = frame[:-1] + bytes([(frame[-1] ^ 0xFF)])
    if verbose:
        print(f"  TX (bad checksum): {bad_frame.hex(' ')}")
    ser.reset_input_buffer()
    ser.write(bad_frame)
    time.sleep(0.5)
    response = ser.read(64)
    if response:
        tr.record("CHECKSUM REJECTION: STM32 bỏ qua frame lỗi", False,
                  f"Nhận được dữ liệu không mong muốn: {response.hex()}")
    else:
        tr.record("CHECKSUM REJECTION: STM32 im lặng khi checksum sai", True)


def test_garbage_resilience(ser, tr, verbose):
    """Gửi dữ liệu rác, sau đó gửi lệnh hợp lệ → STM32 phải phục hồi."""
    print("\n[GRB] GARBAGE RESILIENCE")
    garbage = bytes([0x01, 0x02, 0xAA, 0x03, 0xFF, 0xDE, 0xAD, 0xBE, 0xEF])
    ser.write(garbage)
    time.sleep(0.1)
    ser.reset_input_buffer()

    ok, cmd, payload = send_and_receive(ser, CMD_GET_STATUS, verbose=verbose)
    if ok and cmd == CMD_GET_STATUS:
        tr.record("GARBAGE RESILIENCE: phục hồi sau dữ liệu rác", True)
    else:
        tr.record("GARBAGE RESILIENCE: phục hồi sau dữ liệu rác", False, "Không phản hồi lệnh hợp lệ sau khi nhận rác")


# =====================================================================
# Main
# =====================================================================
def main():
    parser = argparse.ArgumentParser(description="BMS Serial Link - Automation Test")
    parser.add_argument("port", help="COM port của mạch STM32 (VD: COM19 hoặc /dev/ttyUSB0)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (mặc định: 115200)")
    parser.add_argument("--verbose", "-v", action="store_true", help="In chi tiết hex bytes TX/RX")
    parser.add_argument("--ota-test", action="store_true",
                        help="CẢNH BÁO: Bật test gửi 0x55 (sẽ reset mạch vào Bootloader!)")
    args = parser.parse_args()

    print("="*60)
    print("BMS Serial Link - Automation Test v1.0")
    print(f"Port: {args.port} | Baud: {args.baud}")
    print("="*60)

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.1)
    except serial.SerialException as e:
        print(f"\n[ERROR] Không thể mở port {args.port}: {e}")
        sys.exit(1)

    time.sleep(0.2)  # Đợi UART ổn định
    tr = TestResult()

    # Run tests
    test_get_voltages(ser, tr, args.verbose)
    test_get_temps(ser, tr, args.verbose)
    test_get_ir(ser, tr, args.verbose)
    test_get_status(ser, tr, args.verbose)
    original_config = test_get_config(ser, tr, args.verbose)
    test_set_config(ser, tr, args.verbose, original_config)
    test_checksum_rejection(ser, tr, args.verbose)
    test_garbage_resilience(ser, tr, args.verbose)

    if args.ota_test:
        print("\n[OTA] TEST OTA TRIGGER (0x55) - CẢNH BÁO: Mạch sẽ reset!")
        input("Nhấn Enter để xác nhận...")
        ser.write(bytes([0x55]))
        time.sleep(3.0)
        response = ser.read(64)
        if b'RST' in response:
            tr.record("OTA TRIGGER: STM32 phản hồi RST\\r\\n", True)
        else:
            tr.record("OTA TRIGGER: STM32 phản hồi RST\\r\\n", False, f"Raw: {response}")

    ser.close()
    tr.print_summary()
    sys.exit(0 if tr.failed == 0 else 1)


if __name__ == "__main__":
    main()
