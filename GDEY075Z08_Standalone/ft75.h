#pragma once

// FreeType 运行时：字体在 SD 卡、按需读取、MONO 无 hinting、字形 LRU 缓存。
// 两个 face：Regular 与 Bold 各一个文件，bold 由 Fnt.bold 选择。
typedef void (*PutPixelFn)(int x, int y, int c);
void ftSetPutPixel(PutPixelFn fn);
void ftSetSdReboot(bool (*fn)());   // SD 读坏块时由上层重挂载      // 由 .ino 在 setup 里绑定 setPx

bool ftInit();                          // /fonts/shs-r.otf(+ shs-b.otf)，回退 ui.ttc/ttf
int  ftTextWidth(const char* s, int px, bool bold = false);
int  ftCapTop(int px, bool bold = false);   // 'H' 顶到基线距离，用来对齐墨迹位置
bool ftHasGlyph(uint32_t cp);

// 读盘统计：gFtSdReads = 4 KB 块真正落 SD 的次数，gFtGlyphLoads = FT 加载字形次数
extern uint32_t gFtSdReads;
extern uint32_t gFtGlyphLoads;

// yBase 为基线；align 0 左 / 1 中 / 2 右；grey 用棋盘抖动代替灰阶
void ftDraw(int x, int yBase, const char* s, int px, int color,
            int align = 0, bool bold = false, bool grey = false);

// 以 (x, yTop) 为字框顶算墨迹包围盒（与旧位图字同一套坐标约定）
void ftInkBox(const char* s, int px, int x, int yTop, int* bl, int* bt, int* br, int* bb,
              bool bold = false);


