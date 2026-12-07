import sys, time
from epd_bridge import Bridge
from uc8179 import Panel, W, H, PLANE, pat_bars

br = Bridge("COM5", 2_000_000)
print(br.info())


def probe(tag):
    try:
        st, ms, _ = br._frame(br.OP_BUSY, bytes([0]) + (1).to_bytes(2, "little"))
        print(f"  {tag}: BUSY pin = {'LOW(忙)' if st == 1 else 'HIGH(闲)'}")
    except Exception as e:
        print(f"  {tag}: 探针失败 {e}")


probe("上电")
print("reset:", br.reset_pulse(10), "ms")
time.sleep(0.05); probe("reset 后")
print("busy(1,5000):", br.busy(1, 5000))

print("0x91:", br.w(0x91), "ms")
win = bytes([0, 0, 800 // 256, 800 % 256, 0, 0, 480 // 256, 480 % 256, 0x01])
print("0x90:", br.w(0x90, win), "ms")
probe("窗口后")

bw = pat_bars()
print("0x10 cmd:", br.w(0x10), "ms")
print("0x10 data:", round(br.data_stream(bytes(b ^ 0xFF for b in bw)), 1), "ms")
print("0x13 cmd:", br.w(0x13), "ms")
print("0x13 data:", round(br.data_stream(bw), 1), "ms")
probe("数据后")

for c, d in [(0x00, b"\x3f"), (0x01, bytes([7, 7, 0x3F, 0x3F])), (0x82, b"\x28"), (0x50, b"\x10\x07")]:
    print(f"{c:#04x}:", br.w(c, d), "ms")

from uc8179 import LUT_DEFAULT
for k in range(6):
    br.w(0x20 + k, LUT_DEFAULT[k * 42:(k + 1) * 42])
print("LUT 六组 OK")
print("0x04:", br.w(0x04), "ms")
probe("0x04 后")
t0 = time.perf_counter()
try:
    print("busy:", br.busy(1, 20000))
except Exception as e:
    print("busy 卡住:", e)
print("等待耗时", round((time.perf_counter() - t0) * 1000), "ms")
br.close()
