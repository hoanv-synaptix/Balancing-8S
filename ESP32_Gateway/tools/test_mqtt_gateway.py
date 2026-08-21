import paho.mqtt.client as mqtt
import json
import time

BROKER = "broker.hivemq.com"
TOPIC_REQ = "bambo_bms/gateway/telemetry/req"
TOPIC_RES = "bambo_bms/gateway/telemetry/res"
TOPIC_CFG_REQ = "bambo_bms/gateway/config/req"
TOPIC_CFG_RES = "bambo_bms/gateway/config/res"
TOPIC_CFG_SET = "bambo_bms/gateway/config/set"

current_response = None
is_connected = False

def on_connect(client, userdata, flags, reason_code, properties=None):
    global is_connected
    if getattr(reason_code, 'is_failure', False) if hasattr(reason_code, 'is_failure') else reason_code != 0:
        print(f"Lỗi kết nối: {reason_code}")
    else:
        print("Đã kết nối tới Broker!")
        client.subscribe(TOPIC_RES)
        client.subscribe(TOPIC_CFG_RES)
        is_connected = True

def on_message(client, userdata, msg):
    global current_response
    try:
        current_response = json.loads(msg.payload.decode())
    except:
        current_response = msg.payload.decode()

client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
client.on_connect = on_connect
client.on_message = on_message

print(f"Đang kết nối tới {BROKER}...")
client.connect(BROKER, 1883, 60)
client.loop_start()

# Chờ kết nối
start_wait = time.time()
while not is_connected and (time.time() - start_wait) < 5:
    time.sleep(0.1)

if not is_connected:
    print("Không thể kết nối broker! Thoát.")
    exit(1)

def test_telemetry(req_type, expected_type):
    global current_response
    current_response = None
    print(f"\n[TEST] Gửi yêu cầu: {req_type}")
    client.publish(TOPIC_REQ, req_type)
    
    timeout = 3.0
    start = time.time()
    while current_response is None and (time.time() - start) < timeout:
        time.sleep(0.1)
        
    if current_response is None:
        print("  -> [FAIL] Timeout!")
        return False
    elif isinstance(current_response, dict) and current_response.get("type") == expected_type:
        print(f"  -> [PASS] Nhận phản hồi đúng: {current_response}")
        return True
    else:
        print(f"  -> [FAIL] Dữ liệu sai: {current_response}")
        return False

def test_config():
    global current_response
    current_response = None
    print(f"\n[TEST] Đọc cấu hình (GET)")
    client.publish(TOPIC_CFG_REQ, "GET")
    
    timeout = 3.0
    start = time.time()
    while current_response is None and (time.time() - start) < timeout:
        time.sleep(0.1)
        
    if current_response is None:
        print("  -> [FAIL] Timeout!")
        return False
    elif isinstance(current_response, dict) and current_response.get("type") == "CONFIG":
        print(f"  -> [PASS] Cấu hình hiện tại: {current_response}")
        
        # Test Set Config
        print(f"\n[TEST] Ghi cấu hình mới (SET)")
        new_ovp = current_response.get("ovp_mv", 18000) + 10 # Thay đổi 1 chút
        cfg_set = {"ovp_mv": new_ovp}
        current_response = None
        client.publish(TOPIC_CFG_SET, json.dumps(cfg_set))
        
        start = time.time()
        while current_response is None and (time.time() - start) < timeout:
            time.sleep(0.1)
            
        if current_response is None:
            print("  -> [FAIL] Timeout khi SET!")
            return False
        elif isinstance(current_response, dict) and current_response.get("type") == "SET_ACK":
            if current_response.get("status") == "SUCCESS":
                print(f"  -> [PASS] Ghi thành công. Server báo: SUCCESS")
                return True
            else:
                print("  -> [FAIL] Server báo FAILED")
                return False
        else:
            print(f"  -> [FAIL] Dữ liệu sai khi SET: {current_response}")
            return False
    else:
         print(f"  -> [FAIL] Dữ liệu sai: {current_response}")
         return False

passed = 0
tests = 0

tests += 1; passed += test_telemetry("VOL", "VOL")
tests += 1; passed += test_telemetry("TEMP", "TEMP")
tests += 1; passed += test_telemetry("IR", "IR")
tests += 1; passed += test_telemetry("STATUS", "STATUS")
tests += 1; passed += test_config()

print("\n==============================================")
print(f"KẾT QUẢ: {passed}/{tests} Passed")
print("==============================================")

client.loop_stop()
client.disconnect()
