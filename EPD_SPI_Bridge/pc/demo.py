"""透传桥自测：所有命令都从 PC 发出，板子只转发。

用法：  python demo.py [COM口] [波特率]
例：    python demo.py COM5 2000000
"""
import sys
import time

from epd_bridge import Bridge
from uc8179 import Panel, W, H, pat_bars, pat_white, pat_red_on

port = sys.argv[1] if len(sys.argv) > 1 else "COM5"
baud = int(sys.argv[2]) if len(sys.argv) > 2 else 2_000_000

br = Bridge(port, baud, timeout=120)
print("PING ->", br.info())

p = Panel(br)
p.set_spi(10)

bw = pat_bars()
print("plane 生成完毕", len(bw), "字节")

t = p.bw_fast(bw)
print(f"[bw  全屏] " + "  ".join(f"{k}={v*1000:.0f}ms" for k, v in t.items()))

t = p.bw_fast(bw, 100, 100, 200, 120)
print(f"[bw  局刷200x120] " + "  ".join(f"{k}={v*1000:.0f}ms" for k, v in t.items()))

p.set_spi(20)
t = p.bw_fast(bw)
print(f"[bw  全屏@20MHz] " + "  ".join(f"{k}={v*1000:.0f}ms" for k, v in t.items()))

t = p.full_3c(bw, pat_red_on())
print(f"[三色全刷] " + "  ".join(f"{k}={v*1000:.0f}ms" for k, v in t.items()))

br.close()
