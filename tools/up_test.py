import sys, time, json, urllib.request

IP = "192.168.10.140"


def get(path, timeout=10):
    return urllib.request.urlopen("http://%s%s" % (IP, path), timeout=timeout).read()


def wait_dev(sec=180):
    t0 = time.time()
    while time.time() - t0 < sec:
        try:
            get("/api/state", 3)
            return round(time.time() - t0, 1)
        except Exception:
            time.sleep(3)
    return False


def put(fname, name):
    raw = open(fname, "rb").read()
    req = urllib.request.Request("http://%s/api/put" % IP, data=raw,
                                 headers={"Content-Type": "application/octet-stream",
                                          "X-Name": name})
    t0 = time.time()
    try:
        r = urllib.request.urlopen(req, timeout=180)
        return r.status, r.read().decode("utf-8", "replace"), round(time.time() - t0, 2)
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", "replace"), round(time.time() - t0, 2)


if __name__ == "__main__":
    print("boot ok after", wait_dev(), "s")
    print("img before:", get("/api/img").decode())
    for f, n in [("C:/gdey_build/sd_img/01_cartoon.bmp", "01_cartoon.bmp"),
                 ("C:/gdey_build/sd_img/11_luffy.bmp", "11_luffy.bmp")]:
        print(n, "->", put(f, n))
    print("img after:", get("/api/img").decode())
