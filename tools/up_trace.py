"""带串口抓取的上传测试：一边开 COM5 抓日志，一边 POST 一个 BMP。"""
import sys, threading, time, urllib.request

IP = "192.168.10.140"
PORT = "COM5"
path = sys.argv[1] if len(sys.argv) > 1 else r"C:\gdey_build\sd_img\00_calib.bmp"
name = sys.argv[2] if len(sys.argv) > 2 else "00_calib.bmp"

stop = False


def reader():
    import serial
    try:
        s = serial.Serial(PORT, 115200, timeout=0.3)
    except Exception as e:
        print("[serial] open fail:", e)
        return
    t0 = time.time()
    while not stop:
        try:
            ln = s.readline().decode("utf-8", "replace").rstrip()
        except Exception:
            continue
        if ln:
            print("[%6.2f] %s" % (time.time() - t0, ln), flush=True)
    s.close()


th = threading.Thread(target=reader, daemon=True)
th.start()
time.sleep(1.0)

raw = open(path, "rb").read()
req = urllib.request.Request("http://%s/api/put" % IP, data=raw,
                             headers={"Content-Type": "application/octet-stream",
                                      "X-Name": name})
t0 = time.time()
try:
    r = urllib.request.urlopen(req, timeout=180)
    print("PUT", r.status, r.read().decode(), round(time.time() - t0, 2), "s", flush=True)
except urllib.error.HTTPError as e:
    print("PUT ERR", e.code, e.read().decode(), round(time.time() - t0, 2), "s", flush=True)

time.sleep(3)
stop = True
