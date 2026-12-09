import os, time, glob, urllib.request

IP = "192.168.10.140"
SRC = r"C:\gdey_build\sd_img"


def put(fname):
    raw = open(fname, "rb").read()
    nm = os.path.basename(fname)
    req = urllib.request.Request("http://%s/api/put" % IP, data=raw,
                                 headers={"Content-Type": "application/octet-stream", "X-Name": nm})
    t0 = time.time()
    try:
        r = urllib.request.urlopen(req, timeout=120)
        return r.status, r.read().decode("utf-8", "replace"), round(time.time() - t0, 2)
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", "replace"), round(time.time() - t0, 2)
    except Exception as e:
        return "ERR", str(e), round(time.time() - t0, 2)


files = sorted(glob.glob(os.path.join(SRC, "*.bmp")))
print("files:", len(files))
t0 = time.time()
for i, f in enumerate(files):
    s, t, dt = put(f)
    print("[%d/%d] %-22s %s %s %ss" % (i + 1, len(files), os.path.basename(f), s, t, dt), flush=True)
    if s != 200:
        time.sleep(2)
print("total %.1fs" % (time.time() - t0))
print(urllib.request.urlopen("http://%s/api/img" % IP, timeout=15).read().decode())
