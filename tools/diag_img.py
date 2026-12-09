"""抓串口日志 + 触发图片页，看 imgLoad / stretch / remount 打什么。"""
import threading, time, urllib.request, serial, sys

IP = "192.168.10.140"
LOG = r"C:\gdey_build\serial_img.txt"
lines = []
stop = False


def rd():
    try:
        ser = serial.Serial("COM5", 115200, timeout=0.3)
    except Exception as e:
        print("serial open FAIL:", e)
        return
    time.sleep(0.3)
    while not stop:
        try:
            b = ser.readline()
        except Exception:
            break
        if b:
            s = b.decode("utf-8", "ignore").rstrip()
            if s:
                lines.append(s)
    ser.close()


t = threading.Thread(target=rd, daemon=True)
t.start()
time.sleep(2)

# 等 WiFi 连回来
t0 = time.time()
while time.time() - t0 < 90:
    try:
        s = urllib.request.urlopen("http://%s/api/state" % IP, timeout=3).read().decode()
        print("online:", s[:80])
        break
    except Exception:
        time.sleep(3)
else:
    print("板子一直没上线")

time.sleep(2)
try:
    print(urllib.request.urlopen("http://%s/api/page?n=7&img=02_gojo.bmp" % IP, timeout=8).read().decode())
except Exception as e:
    print("jump fail", e)

time.sleep(75)
stop = True
time.sleep(1)
open(LOG, "w", encoding="utf-8").write("\n".join(lines))
print("---- img 相关日志 ----")
for l in lines:
    if "img:" in l or "img " in l or "SD" in l or "stretch" in l:
        print(l)
