// 板载网页控制台：WebServer 跑在 loopTask，控制指令只改标志位 / 邮箱，
// 实际动作（跳页、清缓存、抓帧、落盘、扫目录、重启）由 appTask 在安全点消费，
// 避免和排版、SPI、SD 打架。
#pragma once
#include <WebServer.h>

static WebServer web(80);

// ---------------------------------------------------------------- 快照
#define SHOT_BYTES (SCR_H * ROW_B)          // 480 * 100 = 48 KB
static uint8_t* gShotBuf = nullptr;         // PSRAM
static volatile bool gShotReq = false;      // Web 请求一次快照
static volatile bool gShotReady = false;    // appTask 已复制完
static volatile bool gQuoteClearReq = false;

// 网页改城市 / 倒计时的请求缓冲区（Web 只写这里，appTask 负责联网、落盘、重画）
// apply=1 才跳页刷新；apply=0 只存配置，不扰动屏幕
static volatile bool gCityReq = false, gCdReq = false;
static volatile bool gCityApply = false, gCdApply = false;
static char gCityBuf[40] = "";
static char gCdNameBuf[16] = "";
static char gCdDateBuf[11] = "";
static uint8_t gPayBuf = 15;

// WiFi 改配置：Web 写 cfg + 置位，appTask 落盘后重启
static volatile bool gWifiSaveReq = false;
// 轮播间隔：只改内存立刻生效，落盘交给 appTask（Web 线程不碰 SD），重启后不丢
static volatile bool gTurnSaveReq = false;

// 存储面板：目录扫描同样只能在 appTask 里做，结果放这块缓冲区
static volatile bool gFsReq = false, gFsReady = false, gLogClearReq = false;
static char gFsJson[1700] = "";
static uint64_t gSdTotal = 0, gSdUsed = 0;
static uint32_t gSdStatAt = 0;

// appTask 在帧循环的空隙里调用：把当前平面复制到 PSRAM
static void webShotTake()
{
  if (!gShotReq || !gShotBuf) return;
  gShotReq = false;
  memcpy(gShotBuf, planeBW, SHOT_BYTES);
  gShotReady = true;
}

// 网页 HTML：单文件多页签，切 tab 纯前端
static const char WEB_HTML[] PROGMEM = R"html(<!doctype html><html lang="zh"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>墨水屏控制</title><style>
*{box-sizing:border-box}
body{font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Noto Sans SC",sans-serif;margin:0 auto;padding:14px 14px 34px;max-width:1140px;background:#f3f3f0;color:#1d1d1f}
h1{font-size:18px;margin:0 0 10px}
.tabs{display:flex;flex-wrap:wrap;gap:6px;position:sticky;top:0;z-index:30;background:rgba(243,243,240,.97);padding:8px 0 6px;margin:-2px 0 10px}
.tabs button{flex:0 0 auto;border:1px solid #dcdcd6;background:#fff;border-radius:999px;padding:7px 14px;font-size:14px;color:#444}
.tabs button.on{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.card{background:#fff;border-radius:14px;padding:14px;margin-bottom:12px;box-shadow:0 1px 2px rgba(0,0,0,.06)}
.card h2{font-size:15px;margin:0 0 10px;color:#333;font-weight:600}
.grid{display:grid;grid-template-columns:repeat(2,1fr);gap:8px}
.kv{background:#f7f7f5;border-radius:10px;padding:8px 10px;min-width:0}
.kv i{display:block;font-size:12px;color:#8a8a85;font-style:normal;margin-bottom:2px}
.kv b{font-size:14px;font-weight:600;word-break:break-all}
/* 预览缩到 340 宽，点一下放大到全屏 */
#shotwrap{position:relative;width:100%;max-width:300px;margin:0 auto}
#shot{display:block;width:100%;max-width:300px;margin:0 auto;border:1px solid #e2e2dd;border-radius:10px;background:#fff;cursor:zoom-in}
/* 设备忙（全刷 / 出图）时预览是一张白纸，盖一层说明，别让人以为坏了 */
#shotmask{position:absolute;inset:0;border-radius:10px;background:rgba(255,255,255,.9);display:none;
 align-items:center;justify-content:center;text-align:center;padding:14px;font-size:13px;color:#555;line-height:1.6}
#shotmask b{display:block;font-size:14px;color:#1d1d1f;margin-bottom:2px}
body.busy #shotmask{display:flex}
#shotcard{display:flex;flex-direction:column}
#zoom{position:fixed;inset:0;background:rgba(12,12,14,.94);z-index:99;display:none;align-items:center;justify-content:center;padding:10px;cursor:zoom-out}
#zoom img{max-width:100%;max-height:100%;border-radius:8px}
/* 状态页：桌面把预览和状态并排，手机单列 */
.top{display:grid;grid-template-columns:1fr;gap:12px;align-items:start;margin-bottom:12px}
.top>.card{margin-bottom:0}
@media(min-width:940px){.top{grid-template-columns:330px 1fr}}
/* 宽屏：模式卡改成「左按钮竖排 / 右参数」，别让两个按钮拉成一整行 */
@media(min-width:940px){
 #modecard{display:grid;grid-template-columns:290px 1fr;column-gap:24px;align-items:start}
 #modecard>h2{grid-column:1/-1}
 #modecard .modebar{flex-direction:column;margin-top:0}
 #modecard #opt-info,#modecard #opt-frame{grid-column:2;grid-row:2}
 #modecard .picks{grid-template-columns:repeat(6,1fr)}
 #modecard .picks button{padding:8px 2px;font-size:13px}
}
details.fold{background:#fff;border-radius:14px;padding:0 14px;margin-bottom:12px;box-shadow:0 1px 2px rgba(0,0,0,.06)}
details.fold>summary{list-style:none;cursor:pointer;padding:15px 0;font-size:15px;font-weight:600;color:#333;display:flex;justify-content:space-between;align-items:center}
details.fold>summary::-webkit-details-marker{display:none}
details.fold>summary:after{content:'＋';color:#9a9a94;font-weight:400}
details.fold[open]>summary:after{content:'－'}
details.fold>.foldbody{padding-bottom:14px}
.btnrow{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}
button{font-family:inherit}
.btn{border:1px solid #d8d8d2;background:#fafaf7;border-radius:10px;padding:9px 12px;font-size:14px;color:#222}
.btn.primary{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.btn:active{transform:scale(.98)}
label{display:block;font-size:13px;color:#666;margin:10px 0 4px}
input[type=text],input[type=number],input[type=date],input[type=password]{width:100%;padding:10px;border:1px solid #dcdcd6;border-radius:10px;font-size:15px;background:#fff;color:#222}
input[type=range]{width:100%;margin-top:4px}
.hint{font-size:12px;color:#8a8a85;margin-top:8px;line-height:1.5}
#msg{position:fixed;left:50%;bottom:18px;transform:translateX(-50%);background:#1d1d1f;color:#fff;padding:9px 14px;border-radius:10px;font-size:13px;opacity:0;transition:.25s;pointer-events:none;max-width:88vw}
#msg.on{opacity:1}
.pgs{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:10px}
.pgs button{border:1px solid #d8d8d2;background:#fafaf7;border-radius:10px;padding:10px 6px;font-size:14px;color:#222}
.pgs button.on{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.modebar{display:flex;gap:8px;margin:2px 0 4px}
.mb{flex:1;padding:13px 6px;border-radius:12px;border:1px solid #d8d8d2;background:#fafaf7;font-size:15px;color:#333;text-align:center;line-height:1.25}
.mb span{display:block;font-size:11px;color:#9a9a94;margin-top:3px}
.mb.on{background:#1d1d1f;border-color:#1d1d1f;color:#fff}
.mb.on span{color:#b8b8b2}
.picks{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:6px}
.picks button{border:1px solid #d8d8d2;background:#fafaf7;border-radius:10px;padding:9px 4px;font-size:13px;color:#999}
.picks button.on{background:#eef3ee;border-color:#9bb89b;color:#1d1d1f;font-weight:600}
.off{opacity:.45;pointer-events:none}
.net{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:10px 0;border-bottom:1px solid #f0f0ec}
.net:last-child{border:0}
.bar{height:9px;border-radius:6px;background:#ececea;overflow:hidden}
.bar>s{display:block;height:100%;background:#1d1d1f;text-decoration:none}
.small{font-size:12px;color:#888}
table{width:100%;border-collapse:collapse;font-size:13px}
td{padding:8px 0;border-bottom:1px solid #f2f2ee}
td:last-child{text-align:right;color:#666;white-space:nowrap}
.chip{display:inline-block;width:30px;height:30px;border-radius:8px;border:1px solid #ddd;margin-right:8px;vertical-align:middle}
.iwall{display:grid;grid-template-columns:repeat(auto-fill,minmax(146px,1fr));gap:10px;margin-top:10px}
.it{border:1px solid #e6e6e0;border-radius:10px;overflow:hidden;background:#fafaf7}
.it.fx{border:2px solid #c0392b}
.itph{position:relative;width:100%;aspect-ratio:5/3;background:#eceae6;display:flex;align-items:center;justify-content:center;cursor:pointer}
.itph img{width:100%;height:100%;object-fit:cover;display:block}
.itph span{font-size:12px;color:#aaa}
.itn{font-size:11px;color:#666;padding:5px 6px 0;word-break:break-all;line-height:1.3}
.itb{display:flex;gap:4px;padding:5px 6px 7px}
.itb button{flex:1;padding:5px 4px!important;font-size:12px!important}
.it{position:relative}
.it.cur{box-shadow:inset 0 0 0 2px #2f8f4e}
.it.cur:before{content:'屏上';position:absolute;top:2px;left:7px;z-index:2;background:#2f8f4e;color:#fff;
 font-size:11px;line-height:1.5;padding:0 5px;border-radius:6px}
.it.fx:after{content:'★';position:absolute;top:2px;right:7px;color:#c0392b;font-size:15px;text-shadow:0 0 3px #fff}
/* 顶部任务条：切模式 / 推图这种几十秒的活儿，进度一直在最上面，不用猜 */
#job{position:fixed;left:0;right:0;top:0;z-index:60;background:#1d1d1f;color:#fff;font-size:13px;
 padding:9px 14px 0;transform:translateY(-120%);transition:transform .25s;box-shadow:0 2px 8px rgba(0,0,0,.18)}
#job.on{transform:translateY(0)}
#job .jt{display:block;padding-bottom:7px}
#jobbar{display:block;height:3px;background:rgba(255,255,255,.22);border-radius:2px;overflow:hidden}
#jobbar>s{display:block;height:100%;width:0;background:#8ee08a;transition:width .25s linear}
body.busy .slow:not(.on){opacity:.4;pointer-events:none}   /* 当前模式那个按钮别跟着变灰 */
#off{position:fixed;left:0;right:0;top:0;z-index:61;background:#c0392b;color:#fff;font-size:13px;
 text-align:center;padding:7px;display:none}
#off.on{display:block}
/* 图片预览层：点缩略图先看，再决定推不推，免得手滑白等 53 秒 */
#imgv{position:fixed;inset:0;background:rgba(10,10,12,.94);z-index:98;display:none;align-items:center;justify-content:center;padding:14px}
#imgv.on{display:flex}
#ivbox{background:#fff;border-radius:14px;padding:12px;max-width:520px;width:100%}
#ivi{width:100%;border-radius:10px;display:block;background:#f2f2ee;border:1px solid #e6e6e0}
#ivn{font-size:13px;color:#333;margin:10px 0 2px;word-break:break-all;text-align:center}
</style></head><body>
<h1>7.5″ 墨水屏 · 控制台</h1>

<div class="card" id="modecard">
 <h2>显示模式<span class="small" id="modest" style="float:right">读取中…</span></h2>
 <div class="modebar">
  <button class="mb on slow" id="mb-info" onclick="setMode('info')">信息轮播<span>六页信息自动翻</span></button>
  <button class="mb slow" id="mb-frame" onclick="setMode('frame')">电子相框<span>一张照片定格</span></button>
 </div>
 <div id="opt-info">
  <label>每页停留 <b id="turnv">180</b> 秒</label>
  <input type="range" id="turn" min="30" max="900" step="10" value="180">
  <label>参与轮播的页面（至少留一个）</label>
  <div class="picks" id="picks"></div>
 </div>
 <div id="opt-frame" style="display:none">
  <label>换图间隔</label>
  <div style="display:flex;gap:8px;align-items:center">
   <input type="number" id="iev" min="1" max="1440" step="1" style="flex:1" placeholder="10">
   <span class="small" style="white-space:nowrap">分钟</span>
   <button class="btn" onclick="setIev()">保存</button>
  </div>
  <div class="btnrow">
   <button class="btn" onclick="tabTo('im')">去图库选 / 固定</button>
   <button class="btn slow" onclick="iNext()">立即换一张</button>
  </div>
  <div class="small" id="frlbl" style="margin-top:8px">—</div>
  <div class="hint">相框模式下屏上一直停着这张图，到点才换；换模式点上面那两个大按钮，随时切。</div>
 </div>
</div>

<div class="tabs" id="tabs">
 <button data-k="st" class="on" onclick="tabTo('st')">状态</button>
 <button data-k="wx" onclick="tabTo('wx')">天气</button>
 <button data-k="cd" onclick="tabTo('cd')">倒计时</button>
 <button data-k="scr" onclick="tabTo('scr')">屏幕</button>
 <button data-k="led" onclick="tabTo('led')">灯效</button>
 <button data-k="fs" onclick="tabTo('fs')">存储</button>
 <button data-k="im" onclick="tabTo('im')">图片</button>
</div>

<div id="p-st">
 <div class="top">
  <div class="card" id="shotcard"><h2>屏幕实时预览<span class="small" style="float:right">10 秒刷新</span></h2>
   <div id="shotwrap"><img id="shot" src="/api/shot?t=0" alt="屏幕快照">
    <div id="shotmask"><div><b id="shotmsk">全刷 / 出图</b><br>画面稍后自动更新</div></div></div>
   <div class="hint" style="text-align:center;margin-top:6px">点图片放大</div>
   <div class="pgs" id="pgs"></div>
  </div>
  <div class="card"><h2>设备状态</h2><div class="grid" id="cards"></div></div>
 </div>
 <details class="fold">
  <summary>WiFi 配网</summary>
  <div class="foldbody">
   <div class="small" id="wifist">—</div>
   <div class="btnrow"><button class="btn" onclick="scan()">扫描附近 WiFi</button></div>
   <div id="nets"></div>
   <label>SSID</label><input type="text" id="ssid" placeholder="WiFi 名称">
   <label>密码</label><input type="password" id="pw" placeholder="开放网络留空">
   <div class="btnrow"><button class="btn primary" onclick="wifi()">保存并重启连接</button></div>
   <div class="hint">只支持 2.4G。保存后板子会重启；新配置连不上的话，只能拔卡改 /config.json（串口不受影响）。</div>
  </div>
 </details>
</div>

<div id="p-wx" style="display:none">
 <div class="card"><h2>天气位置</h2>
  <label>城市名（中文）</label>
  <input type="text" id="city" placeholder="如 秦皇岛 / 唐山">
  <div class="btnrow">
   <button class="btn" onclick="setCity(0)">只保存</button>
   <button class="btn primary" onclick="setCity(1)">保存并刷新天气</button>
  </div>
  <div class="hint">经纬度由 open-meteo geocoding 解析后写进 /config.json。“只保存”不动屏幕，下次进天气页才生效。</div>
 </div>
</div>

<div id="p-cd" style="display:none">
 <div class="card"><h2>倒计时</h2>
  <label>发薪日（每月 1–28 号，遇周末提前）</label>
  <input type="number" id="pay" min="1" max="28">
  <label>自定义倒计时名称（≤5 汉字，留空用「元旦」）</label>
  <input type="text" id="cdn" maxlength="5" placeholder="如 年假">
  <label>自定义倒计时日期（留空用「元旦」）</label>
  <input type="date" id="cdd">
  <div class="btnrow">
   <button class="btn" onclick="setCd(0)">只保存</button>
   <button class="btn primary" onclick="setCd(1)">保存并跳到倒计时页</button>
  </div>
  <div class="hint">“只保存”不重画，避免改一半就把屏刷一遍。</div>
 </div>
</div>

<div id="p-scr" style="display:none">
 <div class="card"><h2>维护</h2>
  <div class="btnrow">
   <button class="btn slow" onclick="redraw()">重画当前页</button>
   <button class="btn" onclick="act('/api/quote/clear','金句缓存已清')">清金句缓存</button>
   <button class="btn" onclick="act('/api/market?live=1','行情改为实时')">行情实时</button>
   <button class="btn" onclick="act('/api/market?live=0','行情回到缓存')">行情缓存</button>
   <button class="btn" onclick="shot()">立即抓帧</button>
  </div>
  <div class="hint">跳页按钮在「状态」页预览图下面；轮播节奏和模式在页面最上面的模式条。</div>
 </div>
</div>

<div id="p-led" style="display:none">
 <div class="card"><h2>板载灯</h2>
  <label>亮度 <span id="brightv"></span></label>
  <input type="range" id="bright" min="0" max="255" step="5">
  <label>固定颜色</label>
  <div class="btnrow" id="colors"></div>
  <div class="btnrow"><button class="btn primary" onclick="act('/api/led?color=auto','灯回到自动状态')">回到自动状态</button></div>
  <div class="hint">自动状态下：连网蓝、在线色轮循环、断网红、每推完一页白闪 120 ms。</div>
 </div>
</div>

<div id="p-fs" style="display:none">
 <div class="card"><h2>SD 卡<span class="small" style="float:right" onclick="fsLoad()">刷新</span></h2>
  <div class="bar"><s id="fbar" style="width:0"></s></div>
  <div class="small" id="flab" style="margin:8px 0 12px">读取中…</div>
  <table id="fst"></table>
  <div class="btnrow"><button class="btn" onclick="logClear()">清空日志</button></div>
  <div class="hint">只读视图，只有 /boot.log 允许清空（两代一起删）。</div>
 </div>
</div>

<div id="p-im" style="display:none">
 <div class="card"><h2>上传照片 → 24 档灰</h2>
  <input type="file" id="ifile" accept="image/*" multiple>
  <label>新图默认裁切位置 <span id="ianchv">0.50</span>（0 = 上缘，1 = 下缘）</label>
  <input type="range" id="ianch" min="0" max="1" step="0.02" value="0.5">
  <div class="btnrow">
   <button class="btn" onclick="iAnchor(0)">上</button>
   <button class="btn" onclick="iAnchor(0.5)">中</button>
   <button class="btn" onclick="iAnchor(1)">下</button>
   <button class="btn" onclick="iClear()">清空列表</button>
  </div>
  <div class="hint">选图后点缩略图可以拖动、滚轮/按钮缩放，框里看到的就是上屏内容；缩略图本身就是 24 档上屏效果（同一套 2%/99% 拉伸与分档）。</div>
 </div>
 <div class="card"><h2>待上传<span class="small" style="float:right" id="icnt">0 张</span></h2>
  <div id="ilist"></div>
  <div class="bar" style="margin-top:10px"><s id="ibar" style="width:0"></s></div>
  <div class="small" id="ilab" style="margin-top:8px">—</div>
  <div class="btnrow">
   <button class="btn primary" onclick="iUpload()">转换并上传全部</button>
   <button class="btn" onclick="imgLs()">刷新 /img</button>
  </div>
  <div class="hint">一张约 376 KB。设备正在推图（尤其图片页那 53 秒）时会返回 202/409，脚本会自动等一会儿重试，不用管。</div>
 </div>
 <div class="card"><h2>卡上 /img<span class="small" style="float:right" id="istn">—</span></h2>
  <div class="small" id="ist" style="margin-bottom:8px">—</div>
  <div class="net" style="padding:0 0 10px">
   <div style="flex:1" class="small" id="fixlbl">当前：随机</div>
   <button class="btn" onclick="iUnfix()">取消固定</button>
  </div>
  <div id="iwall" class="iwall"></div>
  <div class="hint">点缩略图 = 看大图，再选「推上屏 / 固定 / 删除」。绿框「屏上」= 此刻屏上那张；红框 ★ = 固定的那张（固定 = 以后每轮都出它，不固定就是随机挑）。</div>
 </div>
</div>

<div id="crop" style="display:none;position:fixed;inset:0;background:rgba(10,10,12,.94);z-index:99;overflow:auto">
 <div style="max-width:860px;margin:0 auto;padding:12px 12px 24px">
  <div style="display:flex;justify-content:space-between;align-items:center;color:#eee;font-size:13px;margin:4px 0 8px">
   <span id="cropname">裁切</span><span id="czoomv">1.00×</span>
  </div>
  <canvas id="cvc" width="800" height="480" style="width:100%;display:block;background:#000;border-radius:10px;touch-action:none"></canvas>
  <div class="small" style="color:#aaa;margin-top:6px">拖动 = 移动；滚轮 = 缩放；框内即上屏的 800×480。</div>
  <div class="btnrow" style="margin-top:10px">
   <button class="btn" onclick="czoom(1.25)">＋放大</button>
   <button class="btn" onclick="czoom(0.8)">－缩小</button>
   <button class="btn" onclick="cfill()">铺满</button>
   <button class="btn" onclick="cwhole()">整图</button>
   <button class="btn" onclick="creset()">复位</button>
   <button class="btn primary" onclick="cok()">确定</button>
   <button class="btn" onclick="cclose()">取消</button>
  </div>
 </div>
</div>

<div id="msg"></div>
<div id="off">设备离线，正在重连…</div>
<div id="job"><span class="jt" id="jobt">—</span><span id="jobbar"><s></s></span></div>
<div id="imgv" onclick="if(event.target.id==='imgv')ivClose()"><div id="ivbox">
 <img id="ivi" alt="图片预览">
 <div id="ivn">—</div>
 <div class="small" id="ivhint" style="text-align:center;color:#8a8a85">上屏效果（160×96 缩略图放大）· 推一张约 53 秒</div>
 <div class="btnrow" style="justify-content:center;margin-top:10px">
  <button class="btn primary slow" id="ivpush" onclick="ivPush()">推上屏</button>
  <button class="btn" id="ivfix" onclick="ivFix()">固定</button>
  <button class="btn" onclick="ivDel()">删除</button>
  <button class="btn" onclick="ivClose()">关闭</button>
 </div>
</div></div>
<div id="zoom" onclick="this.style.display='none'"><img id="zimg" alt="屏幕快照"></div>
<script>
var PAGES=['天气','日历','行情','倒计时','金句','热点','图片'];
var COLORS=[['255,0,0','红'],['0,255,0','绿'],['0,0,255','蓝'],['255,120,0','橙'],['150,0,255','紫'],['255,255,255','白']];
var tab='st';
function q(s){return document.querySelector(s)}
function toast(t){var m=q('#msg');m.textContent=t;m.classList.add('on');clearTimeout(window._tt);window._tt=setTimeout(function(){m.classList.remove('on')},2600)}
function act(u,t){fetch(u).then(function(r){return r.text()}).then(function(x){toast(t||x);setTimeout(poll,800)}).catch(function(e){toast('失败 '+e)})}
// ---- 耗时任务（切模式 / 推图 / 重画）：顶部进度条 + 期间禁用所有慢按钮，防止连点排队
var SLOW={t:0,dur:1,label:''},jobTimer=null;
function slowOk(){if(SLOW.t>Date.now()){toast('还在忙：'+SLOW.label+'，等它跑完');return false}return true}
function slowStart(sec,label){
 SLOW.t=Date.now()+sec*1000;SLOW.dur=sec*1000;SLOW.label=label;
 if(q('#shotmsk'))q('#shotmsk').textContent=label;
 document.body.classList.add('busy');q('#job').classList.add('on');jobTick();
 if(!jobTimer)jobTimer=setInterval(jobTick,250);
}
function jobTick(){
 var left=SLOW.t-Date.now();
 if(left<=0){slowEnd();return}
 q('#jobt').textContent=SLOW.label+' · 还剩 '+Math.ceil(left/1000)+' 秒';
 q('#jobbar').firstChild.style.width=((1-left/SLOW.dur)*100).toFixed(1)+'%';
}
function slowEnd(){
 SLOW.t=0;SLOW.label='';
 document.body.classList.remove('busy');q('#job').classList.remove('on');
 if(jobTimer){clearInterval(jobTimer);jobTimer=null}
 // 活儿干完立刻让界面跟上：状态页重抓一帧、图片页重新标“屏上”，别让人再等一轮轮询
 setTimeout(function(){poll();if(tab==='st')shot();if(tab==='im')imgLs()},400);
}
function tabTo(k){
 tab=k;var i,bs=q('#tabs').children;
 for(i=0;i<bs.length;i++)bs[i].className=(bs[i].getAttribute('data-k')===k?'on':'');
 ['st','wx','cd','scr','led','fs','im'].forEach(function(x){q('#p-'+x).style.display=(x===k?'block':'none')});
 window.scrollTo(0,0);
 if(k!=='im')THQ=[];                     // 离开图片页就把缩略图队列清掉，别占着设备那条单连接
 if(k==='st')shot();
 if(k==='fs')fsLoad();
 if(k==='im')imgLs();
}
function shot(){var s=q('#shot'),u='/api/shot?t='+Date.now();s.src=u;q('#zimg').src=u;}
function card(k,v){return '<div class="kv"><i>'+k+'</i><b>'+v+'</b></div>'}
function fmtUp(s){var h=Math.floor(s/3600),m=Math.floor(s%3600/60);return (h?h+' 小时 ':'')+m+' 分 '+(s%60)+' 秒'}
function gb(b){return (b/1073741824).toFixed(1)+' GB'}
function buildPages(){
 ['pgs'].forEach(function(id){
  var box=q('#'+id);if(box.childElementCount)return;
  PAGES.forEach(function(n,i){var b=document.createElement('button');b.setAttribute('data-n',i);
   if(i===6){                               // 图片不是“第 7 页”，它就是另一个模式，别当成跳页
    b.textContent='看照片';
    b.onclick=function(){setMode('frame')};
   } else {
    b.textContent=n;
    b.onclick=function(){act('/api/page?n='+(i+1),'跳到 '+n)};
   }
   box.appendChild(b)});
 });
 var cb=q('#colors');
 COLORS.forEach(function(c){var b=document.createElement('button');b.className='btn';b.textContent=c[1];
  b.onclick=function(){act('/api/led?color='+c[0],'灯：'+c[1])};cb.appendChild(b)});
}
var OFFN=0;
function poll(){
 if(document.hidden)return;                 // 页面在后台就不刷了，省设备那条单连接
 fetch('/api/state').then(function(r){return r.json()}).then(function(s){
  OFFN=0;q('#off').classList.remove('on');
  render(s);
 }).catch(function(){
  OFFN++;
  q('#cards').innerHTML='<div class="kv"><i>连接</i><b>板子没响应'+(OFFN>1?'（'+OFFN+' 次）':'')+'</b></div>';
  if(OFFN>=2)q('#off').classList.add('on');  // 连续两次失败才报离线，别为一次抖动弹红条
 });
}
function render(s){
 // 别处（或刷新页面之前）发起的全刷，也照样在顶上显示进度
 if(s.fl&&!SLOW.label)slowStart(27,'整屏全刷');
 var isFrame=(Date.now()-MODEPEND<6000)?(MODE==='frame'):(s.info===0);
 q('#cards').innerHTML=
  card('显示模式',(isFrame?'电子相框':'信息轮播')+(s.fl?'　· 整屏全刷中':''))+
  card('当前页',(s.page===6?'照片（相框模式）':PAGES[s.page]+'　'+(s.page+1)+'/'+PAGES.length))+
  card('网络',s.ssid+' · '+s.rssi+' dBm')+
  card('IP',s.ip)+
  card(isFrame?'换图间隔':'翻页间隔',isFrame?(Math.round(s.ieve/60)+' 分钟'):(s.turn+' 秒'))+
  card('已运行',fmtUp(s.up))+
  card('空闲内存',Math.round(s.free/1024)+' KB')+
  card('天气位置',s.city||'—')+
  card('发薪日',s.pay+' 号')+
  card('自定义倒计时',s.cdn?(s.cdn+'　'+(s.cdd||'')):'元旦（未设置）')+
  card('SD 已用',gb(s.sdu)+' / '+gb(s.sdt));
 q('#wifist').textContent='当前 SSID：'+s.ssid+'　信号 '+s.rssi+' dBm';
 q('#pgs').className='pgs'+(isFrame?' off':'');   // 相框模式下六页跳转没有意义，别让人白点
 var bs=document.querySelectorAll('.pgs button');
 for(var i=0;i<bs.length;i++){var n=+bs[i].getAttribute('data-n');
  bs[i].className=(n===s.page?'on ':'')+(n===6?'slow':'');}
 // 顶部模式条 + 模式相关的控件
 applyMode(isFrame?'frame':'info');
 q('#modest').textContent=isFrame?('相框 · 每 '+Math.round(s.ieve/60)+' 分钟换一张')
                                 :('轮播 · 每页 '+s.turn+' 秒');
 if(s.pm!==undefined&&document.activeElement!==q('#picks')){
  var pm=+s.pm||63;if(pm!==maskNow()&&q('#picks').childElementCount)paintMask(pm);
 }
 var t=q('#turn'),b=q('#bright');
 if(document.activeElement!==t){t.value=s.turn;q('#turnv').textContent=s.turn;}
 if(document.activeElement!==b){b.value=s.bright;q('#brightv').textContent=s.bright;}
 if(document.activeElement!==q('#iev')&&s.ieve)q('#iev').value=Math.max(1,Math.round(s.ieve/60));
 q('#frlbl').textContent='正在显示：'+(s.fix?s.fix:'随机挑一张');
 if(document.activeElement!==q('#city'))q('#city').value=s.city||'';
 if(document.activeElement!==q('#pay'))q('#pay').value=s.pay||15;
 if(document.activeElement!==q('#cdn'))q('#cdn').value=s.cdn||'';
 if(document.activeElement!==q('#cdd'))q('#cdd').value=s.cdd||'';
}
function setCity(apply){
 var c=q('#city').value.trim();
 if(!c){toast('城市不能为空');return}
 act('/api/city?name='+encodeURIComponent(c)+'&apply='+(apply?1:0),apply?'正在解析经纬度并刷新天气':'已保存（未刷新屏幕）');
}
function setCd(apply){
 var p=q('#pay').value||15;
 fetch('/api/cd?pay='+encodeURIComponent(p)+'&name='+encodeURIComponent(q('#cdn').value.trim())+
  '&date='+encodeURIComponent(q('#cdd').value||'')+'&apply='+(apply?1:0))
  .then(function(r){return r.text()}).then(function(x){toast(x);setTimeout(poll,800)})
  .catch(function(e){toast('失败 '+e)});
}
function scan(){
 toast('扫描中，约 3 秒…');
 fetch('/api/wifi/scan').then(function(r){return r.json()}).then(function(a){
  if(!a.length){q('#nets').innerHTML='<div class="small" style="padding:8px 0">没扫到，确认是 2.4G 热点</div>';return}
  var h='';a.forEach(function(n){
   h+='<div class="net"><span>'+n.ssid+'</span><span class="small">'+n.rssi+' dBm'+(n.enc?' · 加密':' · 开放')+
      ' <button class="btn" style="padding:4px 9px;font-size:12px">选</button></span></div>';
  });
  q('#nets').innerHTML=h;
  [].forEach.call(q('#nets').querySelectorAll('.net'),function(row){
   row.querySelector('button').onclick=function(){q('#ssid').value=row.querySelector('span').textContent;toast('已填入 SSID')};
  });
  toast('扫到 '+a.length+' 个');
 }).catch(function(){toast('扫描失败')});
}
function wifi(){
 var s=q('#ssid').value.trim(),p=q('#pw').value;
 if(!s){toast('先填 SSID');return}
 if(!confirm('要重启并连接 '+s+' 吗？连不上只能拔 SD 卡改配置'))return;
 fetch('/api/wifi/connect?ssid='+encodeURIComponent(s)+'&pass='+encodeURIComponent(p))
  .then(function(r){return r.text()}).then(function(x){toast(x)}).catch(function(e){toast('失败 '+e)});
}
function sz(b){if(b>1073741824)return (b/1073741824).toFixed(1)+' GB';if(b>1048576)return (b/1048576).toFixed(1)+' MB';if(b>1024)return (b/1024).toFixed(1)+' KB';return b+' B'}
function fsLoad(){
 q('#fst').innerHTML='';
 q('#flab').textContent='读取中…';
 fetch('/api/fs').then(function(r){return r.json()}).then(function(o){
  if(!o.items){q('#flab').textContent='板子忙，稍后再试';return}
  var pct=o.total?(o.used/o.total*100):0;
  q('#fbar').style.width=pct.toFixed(1)+'%';
  q('#flab').textContent='已用 '+sz(o.used)+' / 共 '+sz(o.total)+'（'+pct.toFixed(1)+'%）';
  var h='';o.items.forEach(function(it){
   h+='<tr><td>'+it.n+(it.c?' <span class="small">'+it.c+' 个</span>':'')+'</td><td>'+sz(it.s)+'</td></tr>';
  });
  q('#fst').innerHTML=h;
 }).catch(function(){q('#flab').textContent='读取失败'});
}
function logClear(){
 if(!confirm('清空 /boot.log 和 /boot.log.1？'))return;
 fetch('/api/log/clear').then(function(r){return r.text()}).then(function(x){toast(x);setTimeout(fsLoad,1200)}).catch(function(e){toast('失败 '+e)});
}
// ---- 图片上传：网页里裁切 + 灰度 + 打包 8 位 BMP（设备只收成品）
var REF=[0.209,0.241,0.271,0.303,0.343,0.370,0.404,0.425,0.466,0.504,0.541,0.564,0.586,0.609,0.626,0.643,0.718,0.740,0.762,0.800,0.834,0.873,0.921,0.952,1.000];
var IMGS=[],iBusy=false;
function pad2(n){return n<10?'0'+n:''+n}
function slug(s){var r=s.replace(/\.[^.]+$/,'').replace(/[^A-Za-z0-9_-]/g,'').substring(0,20);return r||'img'}
function iLut(lo,hi){
 var cut=[],i,lut=new Uint8Array(256);
 for(i=0;i<24;i++)cut.push((REF[i]+REF[i+1])/2);
 for(var v=0;v<256;v++){var L=(v-lo)/Math.max(1,hi-lo);if(L<0)L=0;if(L>1)L=1;
  var lv=0;for(i=0;i<24;i++)if(L>=cut[i])lv=i+1;lut[v]=Math.round(REF[lv]*255)}
 return lut
}
// 和固件 imgLoad 一致的 2%/99% 分位拉伸：两端口径一字不差，预览才可信
function iStat(g){
 var h=new Uint32Array(256),i,c=0,t=g.length,lo=0,hi=255,got=false;
 for(i=0;i<t;i++)h[g[i]]++;
 var c2=(t*2/100)|0,c99=(t*99/100)|0;
 for(i=0;i<256;i++){c+=h[i];if(!got&&c>=c2){lo=i;got=true}if(c>=c99){hi=i;break}}
 if(hi<=lo){lo=0;hi=255}
 return {lo:lo,hi:hi}
}
// 初始裁切：短边铺满 800×480，按锚点 a 决定竖直位置
function iFit(it){
 var k=Math.max(800/it.bm.width,480/it.bm.height);
 it.ck=k;
 it.cx=(800-it.bm.width*k)/2;
 it.cy=(480-it.bm.height*k)*(it.ay==null?it.a:it.ay);
}
// 按 it.ck / it.cx / it.cy 裁成 800×480 并算灰度
function iCrop(it){
 var c=document.createElement('canvas');c.width=800;c.height=480;
 var x=c.getContext('2d',{willReadFrequently:true});
 x.fillStyle='#fff';x.fillRect(0,0,800,480);
 x.drawImage(it.bm,it.cx,it.cy,it.bm.width*it.ck,it.bm.height*it.ck);
 var d=x.getImageData(0,0,800,480).data,g=new Uint8Array(384000),i,v=0;
 for(i=0;i<d.length;i+=4){g[v++]=(d[i]*30+d[i+1]*59+d[i+2]*11)/100|0}
 var cv={g:g},st=iStat(g);
 cv.lo=st.lo;cv.hi=st.hi;
 return cv
}
function iPrev(cv){
 var lut=iLut(cv.lo,cv.hi),c=document.createElement('canvas');c.width=800;c.height=480;
 var x=c.getContext('2d'),im=x.createImageData(800,480),d=im.data,i;
 for(i=0;i<384000;i++){var y=lut[cv.g[i]];d[i*4]=y;d[i*4+1]=y;d[i*4+2]=y;d[i*4+3]=255}
 x.putImageData(im,0,0);
 var s=document.createElement('canvas');s.width=200;s.height=120;
 s.getContext('2d').drawImage(c,0,0,200,120);
 return s.toDataURL('image/png')
}
function iBmp(g){
 var size=1078+384000,b=new Uint8Array(size),o=0,i,y,x;
 function u8(v){b[o++]=v&255}
 function u16(v){b[o++]=v&255;b[o++]=(v>>8)&255}
 function u32(v){b[o++]=v&255;b[o++]=(v>>8)&255;b[o++]=(v>>16)&255;b[o++]=(v>>24)&255}
 u8(66);u8(77);u32(size);u16(0);u16(0);u32(1078);
 u32(40);u32(800);u32(480);u16(1);u16(8);u32(0);u32(384000);u32(2835);u32(2835);u32(256);u32(256);
 for(i=0;i<256;i++){b[o++]=i;b[o++]=i;b[o++]=i;b[o++]=0}
 for(y=479;y>=0;y--){var r=y*800;for(x=0;x<800;x++)b[o++]=g[r+x]}
 return b
}
function iUpdate(it){
 if(!it.bm){iRender();return}
 if(!it.ck)iFit(it);
 var cv=iCrop(it);
 it.g=cv.g;it.pv=iPrev(cv);it.ok=0;
 iRender();
}
function iRender(){
 var h='';
 IMGS.forEach(function(it,i){
  h+='<div class="net" style="align-items:flex-start">';
  h+=it.pv?'<img src="'+it.pv+'" onclick="iEdit('+i+')" style="width:120px;border:1px solid #e2e2dd;border-radius:8px;cursor:zoom-in">'
          :'<div style="width:120px;height:72px;border:1px solid #e2e2dd;border-radius:8px;line-height:72px;text-align:center;font-size:12px;color:#999">转换中</div>';
  h+='<div style="flex:1;min-width:0;margin-left:10px">';
  h+='<div class="small" style="word-break:break-all">'+pad2(i+1)+'. '+it.name+'</div>';
  h+='<div class="btnrow" style="margin-top:6px">';
  h+='<button class="btn" style="padding:6px 10px" onclick="iEdit('+i+')">放大/裁切</button>';
  h+='<button class="btn" style="padding:6px 10px" onclick="iDrop('+i+')">移除</button>';
  h+='</div>';
  h+='<div class="small">'+(it.ok?'已上传':'待上传')+(it.ck?' · '+it.ck.toFixed(2)+'×':'')+'</div>';
  h+='</div></div>';
 });
 q('#ilist').innerHTML=h||'<div class="small" style="padding:8px 0">还没有选图</div>';
 q('#icnt').textContent=IMGS.length+' 张';
}
function iDrop(i){IMGS.splice(i,1);iRender()}
function iAnchor(v){q('#ianch').value=v;q('#ianchv').textContent=v.toFixed(2)}
function iClear(){IMGS=[];iRender();q('#ibar').style.width='0';q('#ilab').textContent='—'}
// ---- 裁切器：拖动平移、滚轮/按钮缩放，框内即上屏 800×480
var CE=null,ck=1,cox=0,coy=0,cdrag=null;
function cdraw(){
 if(!CE)return;
 var cv=q('#cvc'),x=cv.getContext('2d');
 x.setTransform(1,0,0,1,0,0);
 x.fillStyle='#111';x.fillRect(0,0,800,480);
 x.save();x.beginPath();x.rect(0,0,800,480);x.clip();
 x.drawImage(CE.bm,cox,coy,CE.bm.width*ck,CE.bm.height*ck);
 x.restore();
 var base=Math.max(800/CE.bm.width,480/CE.bm.height);
 q('#czoomv').textContent=(ck/base).toFixed(2)+'×';
 q('#cropname').textContent=CE.name;
}
function iEdit(i){
 var it=IMGS[i];
 if(!it)return;
 if(!it.bm){toast('还在解码，等一下');return}
 CE=it;
 if(!it.ck)iFit(it);
 ck=it.ck;cox=it.cx;coy=it.cy;
 q('#crop').style.display='block';
 cdraw();
}
function czoomAt(f,mx,my){
 if(!CE)return;
 var base=Math.max(800/CE.bm.width,480/CE.bm.height);
 var k2=Math.min(base*12,Math.max(base*0.12,ck*f));
 if(k2===ck)return;
 cox=mx-(mx-cox)*(k2/ck);coy=my-(my-coy)*(k2/ck);ck=k2;
 cdraw();
}
function czoom(f){czoomAt(f,400,240)}
function cfill(){if(!CE)return;var k=Math.max(800/CE.bm.width,480/CE.bm.height);ck=k;cox=(800-CE.bm.width*k)/2;coy=(480-CE.bm.height*k)/2;cdraw()}
function cwhole(){if(!CE)return;var k=Math.min(800/CE.bm.width,480/CE.bm.height);ck=k;cox=(800-CE.bm.width*k)/2;coy=(480-CE.bm.height*k)/2;cdraw()}
function creset(){if(!CE)return;iFit(CE);ck=CE.ck;cox=CE.cx;coy=CE.cy;cdraw()}
function cok(){
 if(!CE)return;
 CE.ck=ck;CE.cx=cox;CE.cy=coy;
 var cv=iCrop(CE);
 CE.g=cv.g;CE.pv=iPrev(cv);CE.ok=0;
 iRender();cclose();toast('裁切已应用，记得上传');
}
function cclose(){q('#crop').style.display='none';CE=null}
(function(){
 var cv=q('#cvc');
 cv.addEventListener('pointerdown',function(e){
  if(!CE)return;cdrag={x:e.clientX,y:e.clientY,cx:cox,cy:coy};
  try{cv.setPointerCapture(e.pointerId)}catch(_){}
 });
 cv.addEventListener('pointermove',function(e){
  if(!cdrag||!CE)return;
  var r=cv.getBoundingClientRect(),s=800/Math.max(1,r.width);
  cox=cdrag.cx+(e.clientX-cdrag.x)*s;
  coy=cdrag.cy+(e.clientY-cdrag.y)*s;
  cdraw();
 });
 function up(){cdrag=null}
 cv.addEventListener('pointerup',up);
 cv.addEventListener('pointercancel',up);
 cv.addEventListener('wheel',function(e){
  if(!CE)return;
  e.preventDefault();
  var r=cv.getBoundingClientRect();
  var mx=(e.clientX-r.left)*800/Math.max(1,r.width);
  var my=(e.clientY-r.top)*480/Math.max(1,r.height);
  czoomAt(e.deltaY<0?1.15:1/1.15,mx,my);
 },{passive:false});
})();
q('#ianch').oninput=function(){q('#ianchv').textContent=(+this.value).toFixed(2)};
q('#ifile').onchange=function(e){
 var a=+q('#ianch').value;
 [].forEach.call(e.target.files,function(f){
  var it={name:f.name,a:a,ok:0};
  IMGS.push(it);iRender();
  createImageBitmap(f).then(function(bm){it.bm=bm;iFit(it);iUpdate(it)})
   .catch(function(){toast('解码失败：'+f.name)});
 });
 e.target.value='';
};
function iUpload(){
 if(iBusy){toast('正在上传，等它跑完');return}
 if(!IMGS.length){toast('先选图');return}
 iBusy=true;
 var i=0,tryN=0;
 function step(){
  if(i>=IMGS.length){iBusy=false;q('#ilab').textContent='全部完成';q('#ibar').style.width='100%';
   var bad=IMGS.filter(function(x){return !x.ok});
   toast(bad.length?('传完，还有 '+bad.length+' 张没成功'):'已上传 '+IMGS.length+' 张 · 点缩略图看大图或推上屏');
   IMGS=bad;iRender();setTimeout(imgLs,600);return}
  var it=IMGS[i];
  if(!it.g){i++;setTimeout(step,0);return}
  q('#ilab').textContent='上传 '+(i+1)+'/'+IMGS.length+' · '+it.name;
  q('#ibar').style.width=(i/IMGS.length*100).toFixed(1)+'%';
  var nm=pad2(i+1)+'_'+slug(it.name)+'.bmp';
  fetch('/api/put',{method:'POST',headers:{'Content-Type':'application/octet-stream','X-Name':nm},body:new Blob([iBmp(it.g)],{type:'application/octet-stream'})})
   .then(function(r){return r.text().then(function(t){return{s:r.status,t:t}})})
   .then(function(o){
    if(o.s===200){it.ok=1;i++;tryN=0;iRender();step()}
    else if(o.s===409||o.s===503){tryN++;if(tryN>8){toast('设备一直忙，跳过');i++;tryN=0;step()}else{q('#ilab').textContent='设备忙，15 秒后重试…';setTimeout(step,15000)}}
    else{toast('失败 '+o.s+'：'+o.t);i++;tryN=0;step()}
   }).catch(function(e){toast('网络失败');i++;tryN=0;step()});
 }
 step();
}
function imgLs(tryN){
 tryN=tryN||0;
 fetch('/api/img').then(function(r){return r.json()}).then(function(o){
  if(!o||!o.items){
   q('#ist').textContent='板子忙（正在推页），重试中…'+(tryN?' '+tryN:'');
   if(tryN<6)setTimeout(function(){imgLs(tryN+1)},8000);
   else q('#ist').textContent='板子一直忙，等这页推完再点刷新';
   return}
  q('#istn').textContent=o.n+' 张';
  FIXN=o.fix||'';CURN=o.cur||'';
  q('#ist').textContent='/img 共 '+o.n+' 张 · '+sz(o.used);
  q('#fixlbl').textContent=(o.fix?('当前：固定 '+o.fix):'当前：随机')+(o.cur?('　·　屏上 '+o.cur):'');
  var h='';o.items.forEach(function(x,i){
   x._i=i;
   h+='<div class="it'+(o.fix===x.n?' fx':'')+(o.cur===x.n?' cur':'')+'" id="it_'+i+'">'
     +'<div class="itph" onclick="ivOpen(\''+x.n+'\',this)"><span>…</span></div>'
     +'<div class="itn">'+x.n+'</div>'
     +'</div>';
  });
  q('#iwall').innerHTML=h||'<div class="small" style="padding:8px 0">卡上还没有图</div>';
  thLoad(o.items);
 }).catch(function(){q('#ist').textContent='读取失败'});
}
// 缩略图串行拉：板子一次只处理一个连接，30 张一起发会把它堵住
var THQ=[],THBusy=false;
function thLoad(items){THQ=items.slice();THBusy=false;thStep()}
function thStep(){
 if(THBusy)return;
 var x=THQ.shift();if(!x)return;
 THBusy=true;
 var d=document.getElementById('it_'+x._i);
 if(!d){THBusy=false;thStep();return}
 var box=d.firstChild;
 function done(){THBusy=false;thStep()}
 var im=new Image(),att=0;
 function go(){im.src='/api/thumb?name='+encodeURIComponent(x.n)+'&v='+x.s+'&r='+att}
 im.onload=function(){
  if(box){box.innerHTML='';im.style.width='100%';im.style.height='100%';im.style.objectFit='cover';im.style.display='block';box.appendChild(im);box.title=x.n}
  done()};
 im.onerror=function(){
  if(att++<1){setTimeout(go,600);return}      // SD 偶发读失败，重来一次
  if(box)box.innerHTML='<span>读不到</span>';done()};
 go();
}
// 推一张图上屏（53 s）——只从预览层里点，别让缩略图一碰就把屏占掉
function iShow(n){
 if(!slowOk())return;
 slowStart(56,(MODE==='frame'?'换成 ':'推图 ')+n);
 tabTo('st');                            // 跳到状态页，能直接看它上屏
 fetch('/api/page?n=7&img='+encodeURIComponent(n)).then(function(){setTimeout(poll,600)})
  .catch(function(){toast('跳页失败');slowEnd()});
}
// ---- 图片预览层：点缩略图先看大图，再决定推 / 固定 / 删
var IV={n:'',fix:''},FIXN='',CURN='';
function ivOpen(n,el){
 IV.n=n;IV.fix=FIXN;
 // 缩略图墙上已经拉下来的那张直接复用，点开就是图，不用再排到设备那条单连接后面等
 var im=el&&el.querySelector?el.querySelector('img'):null;
 q('#ivi').src=(im&&im.getAttribute('src'))?im.getAttribute('src'):('/api/thumb?name='+encodeURIComponent(n)+'&v='+Date.now());
 q('#ivn').textContent=n+(n===CURN?'　（正在屏上）':'');
 q('#ivfix').textContent=(IV.fix===n)?'取消固定':'固定这张';
 // 相框模式点“推上屏”其实就是立刻换成这张，用词跟着模式走
 q('#ivpush').textContent=(MODE==='frame')?'现在换成这张':'推上屏';
 q('#ivhint').textContent=(MODE==='frame')
  ?'「现在换成这张」只换这一次；以后每轮都要它，就点「固定这张」'
  :'上屏效果（160×96 缩略图放大）· 推一张约 53 秒';
 q('#imgv').classList.add('on');
}
function ivClose(){q('#imgv').classList.remove('on');IV={n:'',fix:''}}
function ivPush(){var n=IV.n;ivClose();if(n)iShow(n)}
function ivFix(){
 var n=IV.n;if(!n)return;
 if(IV.fix===n){iUnfix();}else{iFix(n);}
 setTimeout(ivClose,200);
}
function ivDel(){var n=IV.n;ivClose();if(n)iDel(n)}
// ---- 显示模式：两个大按钮，互斥，点了立刻切（固件那边 1 秒内响应）
var MODE='info', MODEPEND=0;   // MODEPEND：刚点完的 6 秒内不拿旧状态覆盖界面（3 s 轮询会有回包竞态）
function setMode(m){
 if(m===MODE){return}
 if(!slowOk())return;
 MODE=m;MODEPEND=Date.now();applyMode();
 slowStart(m==='info'?36:58,m==='info'?'切到信息轮播：整屏全刷':'切到电子相框：全刷 + 出图');
 tabTo('st');
 fetch('/api/cast?mode='+m).then(function(r){return r.text()}).then(function(t){
  setTimeout(poll,1200);
 }).catch(function(){toast('切换失败');MODEPEND=0;slowEnd();poll()});
}
// 相框模式立刻换一张
function iNext(){
 if(!slowOk())return;
 slowStart(56,'换下一张');
 act('/api/cast?mode=frame&next=1','');
}
// 维护页重画当前页（最多要 28 s）
function redraw(){
 if(MODE==='frame'){toast('相框模式没有信息页可重画，用「立即换一张」');return}
 if(!slowOk())return;
 slowStart(32,'重画当前页');
 act('/api/refresh','');
}
 function applyMode(s){
 var m=s||MODE;MODE=m;
 q('#mb-info').className='mb slow'+(m==='info'?' on':'');
 q('#mb-frame').className='mb slow'+(m==='frame'?' on':'');
 q('#opt-info').style.display=(m==='info'?'block':'none');
 q('#opt-frame').style.display=(m==='frame'?'block':'none');
}
// 六页勾选：至少留一个，取消到零个时自动拒绝
function buildPicks(){
 var box=q('#picks');if(box.childElementCount)return;
 for(var i=0;i<6;i++){
  (function(i){
   var b=document.createElement('button');b.setAttribute('data-i',i);b.textContent=PAGES[i];
   b.onclick=function(){togglePick(i)};box.appendChild(b);
  })(i);
 }
}
function maskNow(){
 var bs=q('#picks').children,m=0;
 for(var i=0;i<bs.length;i++)if(bs[i].className==='on')m|=(1<<i);
 return m;
}
function paintMask(m){
 var bs=q('#picks').children;
 for(var i=0;i<bs.length;i++)bs[i].className=((m>>i)&1)?'on':'';
}
function togglePick(i){
 var m=maskNow()^(1<<i);
 if(!m){toast('至少要留一页参与轮播');return}
 paintMask(m);
 fetch('/api/pages?mask='+m).then(function(r){return r.text()}).then(function(t){toast(t);setTimeout(poll,800)}).catch(function(){toast('保存失败')});
}
function setIev(){
 var v=parseInt(q('#iev').value,10);
 if(!v||v<1||v>1440){toast('间隔 1–1440 分钟');return}
 act('/api/imgevery?sec='+(v*60),'换图间隔 '+v+' 分钟');
}
function iFix(n){
 fetch('/api/fix?name='+encodeURIComponent(n)).then(function(r){return r.text()}).then(function(t){
  toast(t+(MODE==='frame'?'，下一张就是它':'，点缩略图上屏'));imgLs()}).catch(function(){toast('固定失败')});
}
function iUnfix(){
 fetch('/api/fix?name=0').then(function(r){return r.text()}).then(function(t){toast(t);imgLs()}).catch(function(){toast('取消失败')});
}
function iDel(n){
 if(!confirm('删除卡上的 '+n+' ？'))return;
 fetch('/api/del?name='+encodeURIComponent(n)).then(function(r){return r.text()}).then(function(t){toast(t);imgLs()}).catch(function(){toast('删除失败')});
}

q('#shot').onclick=function(){q('#zimg').src=this.src;q('#zoom').style.display='flex'};
q('#turn').oninput=function(){q('#turnv').textContent=this.value};
q('#turn').onchange=function(){act('/api/turn?sec='+this.value,'每页停留 '+this.value+' 秒')};
q('#bright').oninput=function(){q('#brightv').textContent=this.value};
q('#bright').onchange=function(){act('/api/led?bright='+this.value,'亮度 '+this.value)};
buildPages();buildPicks();paintMask(63);applyMode('info');poll();
setInterval(poll,3000);
document.addEventListener('visibilitychange',function(){if(!document.hidden)poll()});   // 切回来立刻取一次最新状态
document.addEventListener('keydown',function(e){                                        // Esc 关掉两个遮罩
 if(e.key==='Escape'){q('#imgv').classList.remove('on');q('#zoom').style.display='none';}
});
// 状态页预览 10 秒一刷；设备在忙（全刷 / 推图）或页面在后台时不刷，省得跟重活抢那张单连接
setInterval(function(){if(tab==='st'&&!document.hidden&&!(SLOW.t>Date.now()))shot()},10000);
</script></body></html>)html";

// ---------------------------------------------------------------- BMP 输出
// 800x480 1bpp，底行在前；planeBW 里 1=白、0=黑，调色板 index0 黑 / index1 白。
// 拼成一整块再发：原来 480 次 sendContent（每行一次），现在一次 48 KB。
static uint8_t* gShotFile = nullptr;             // 62 B 头 + 48 KB 像素，PSRAM

// 图片页不画 planeBW（数据在 24 档级号表里），快照就单独合一张 400x240 8 位灰图，
// 按 REF 表把级号还原成亮度，和屏上看到的是一个意思。
#define PREV_W 400
#define PREV_H 240
static uint8_t* gPrevFile = nullptr;

static void sendImgPreview()
{
  const uint32_t off = 1078;                       // 14+40+1024
  const uint32_t rowB = PREV_W;
  const uint32_t imgBytes = rowB * PREV_H;         // 96000
  const uint32_t fileSize = off + imgBytes;
  if (!gPrevFile) {
    gPrevFile = (uint8_t*)heap_caps_malloc(fileSize, MALLOC_CAP_SPIRAM);
    if (!gPrevFile) { web.send(507, "text/plain", "no psram preview"); return; }
  }
  uint8_t* f = gPrevFile;
  memset(f, 0, off);
  f[0] = 'B'; f[1] = 'M';
  auto p32 = [](uint8_t* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; };
  auto p16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  p32(f + 2, fileSize);
  p32(f + 10, off);
  p32(f + 14, 40);
  p32(f + 18, PREV_W);
  p32(f + 22, PREV_H);                             // 正高度 = 底行在前
  p16(f + 26, 1);
  p16(f + 28, 8);
  p32(f + 34, imgBytes);
  p32(f + 38, 2835); p32(f + 42, 2835);
  p32(f + 46, 256);                                // 调色板 256 级灰
  p32(f + 50, 0);
  for (int i = 0; i < 256; i++) {
    f[54 + i * 4] = (uint8_t)i; f[55 + i * 4] = (uint8_t)i;
    f[56 + i * 4] = (uint8_t)i; f[57 + i * 4] = 0;
  }
  for (int y = 0; y < PREV_H; y++) {
    uint8_t* row = f + off + (size_t)(PREV_H - 1 - y) * rowB;
    const uint8_t* src = gImgLv + (size_t)(y * 2) * IMG_W;   // 2x2 取左上，400x240
    for (int x = 0; x < PREV_W; x++) {
      uint8_t lv = src[x * 2];
      row[x] = (lv >= 24) ? 255 : (uint8_t)(IMG_REF[lv] * 255.0f);
    }
  }
  web.setContentLength(fileSize);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)f, fileSize);
}

static void handleShot()
{
  if (page == PAGE_IMG && gImgLv) { sendImgPreview(); return; }
  if (!gShotBuf) { web.send(503, "text/plain", "no psram buffer"); return; }
  gShotReady = false;
  gShotReq = true;
  uint32_t t0 = millis();
  // 等 appTask 复制平面；这期间把灯继续跑起来，别让网页点一下灯就僵住
  while (!gShotReady && millis() - t0 < 7000) { ledTick(); delay(20); }
  // 超时也照发：gShotBuf 里是上一次的快照，宁可给旧帧也别让网页显示破图
  if (!gShotReady) Serial.println("web: shot stale (appTask busy)");

  if (!gShotFile) {
    gShotFile = (uint8_t*)heap_caps_malloc(SHOT_BYTES + 62, MALLOC_CAP_SPIRAM);
    if (!gShotFile) { web.send(507, "text/plain", "no psram file buffer"); return; }
  }

  const uint32_t rowB = ROW_B;                    // 100
  const uint32_t imgBytes = rowB * SCR_H;         // 48000
  const uint32_t fileSize = 62 + imgBytes;
  uint8_t* f = gShotFile;
  memset(f, 0, 62);
  f[0] = 'B'; f[1] = 'M';
  auto put32 = [](uint8_t* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; };
  auto put16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  put32(f + 2, fileSize);
  put32(f + 10, 62);                              // 像素数据偏移
  put32(f + 14, 40);                              // BITMAPINFOHEADER
  put32(f + 18, SCR_W);                           // 宽
  put32(f + 22, SCR_H);                           // 高（正数=底行在前）
  put16(f + 26, 1);                               // planes
  put16(f + 28, 1);                               // bpp
  put32(f + 34, imgBytes);
  put32(f + 38, 2835); put32(f + 42, 2835);       // 72 dpi
  put32(f + 46, 2);                               // 调色板 2 色
  f[54] = 0; f[55] = 0; f[56] = 0; f[57] = 0;                    // 黑
  f[58] = 255; f[59] = 255; f[60] = 255; f[61] = 0;              // 白

  for (int y = 0; y < SCR_H; y++)                 // 平面第 y 行 -> 文件倒数第 y 行
    memcpy(f + 62 + (size_t)(SCR_H - 1 - y) * rowB, gShotBuf + (size_t)y * rowB, rowB);

  web.setContentLength(fileSize);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)f, fileSize);
  gShotReady = false;
}

// ---------------------------------------------------------------- 状态
// 城市名、倒计时名都是用户手输的，里面一个引号就能把整条 JSON 弄坏
static void jsonEsc(const char* src, char* dst, size_t n)
{
  size_t o = 0;
  if (!src || n == 0) { if (n) dst[0] = 0; return; }
  for (const char* p = src; *p && o + 7 < n; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
    else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
    else if (c == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
    else if (c == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
    else if (c < 0x20) { o += (size_t)snprintf(dst + o, n - o, "\\u%04x", c); }
    else dst[o++] = (char)c;
  }
  dst[o] = 0;
}

static void handleState()
{
  char cCity[64], cName[32], cSsid[48], cFix[40];
  jsonEsc(cfg.city, cCity, sizeof(cCity));
  jsonEsc(cfg.cdName, cName, sizeof(cName));
  jsonEsc(cfg.ssid, cSsid, sizeof(cSsid));
  jsonEsc(gImgForce, cFix, sizeof(cFix));
  int pv = gPageVis;                       // 报屏上真实的页，不报预渲染时被临时改过的 page
  if (pv < 0 || pv >= PAGE_COUNT) pv = 0;
  char buf[820];
  snprintf(buf, sizeof(buf),
           "{\"page\":%d,\"name\":\"%s\",\"turn\":%u,\"rssi\":%d,\"ip\":\"%s\","
           "\"bright\":%u,\"free\":%u,\"ink\":%lu,\"pre\":%d,\"up\":%lu,"
           "\"city\":\"%s\",\"pay\":%u,\"cdn\":\"%s\",\"cdd\":\"%s\",\"lat\":%.3f,\"lon\":%.3f,"
           "\"ssid\":\"%s\",\"fix\":\"%s\",\"cast\":%d,\"info\":%d,\"ieve\":%u,\"pm\":%u,\"fl\":%d,\"sdt\":%llu,\"sdu\":%llu}",
           pv, PAGE_NAMES[pv], (unsigned)cfg.turn, (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), (unsigned)gLedBright,
           (unsigned)ESP.getFreeHeap(), (unsigned long)blackPixels(),
           (int)gReadyPage, (unsigned long)(millis() / 1000),
           cCity, (unsigned)cfg.payday, cName, cfg.cdDate, cfg.lat, cfg.lon,
           cSsid, cFix, (int)cfg.imgOn, (int)cfg.infoOn, (unsigned)cfg.imgEvery,
           (unsigned)cfg.pageMask, (int)gModeFlushing,
           (unsigned long long)gSdTotal, (unsigned long long)gSdUsed);
  web.send(200, "application/json", buf);
}

// ---------------------------------------------------------------- 天气 / 倒计时
// 天气位置：只填城市名，经纬度由 open-meteo geocoding 解析
static void handleCity()
{
  String s = web.hasArg("name") ? web.arg("name") : String("");
  s.trim();
  if (s.length() == 0 || s.length() >= sizeof(gCityBuf)) {
    web.send(400, "text/plain", "city name 1..39 bytes");
    return;
  }
  snprintf(gCityBuf, sizeof(gCityBuf), "%s", s.c_str());
  gCityApply = web.hasArg("apply") ? (web.arg("apply").toInt() != 0) : true;
  gCityReq = true;
  web.send(200, "text/plain", gCityApply ? "已提交：解析经纬度并刷新天气页"
                                         : "已保存：下次进天气页生效");
}

// 倒计时：发薪日（1..28）+ 自定义事件（名称可选，日期 YYYY-MM-DD 可空=用元旦）
static void handleCd()
{
  int pay = web.hasArg("pay") ? web.arg("pay").toInt() : (int)cfg.payday;
  if (pay < 1 || pay > 28) { web.send(400, "text/plain", "pay 1..28"); return; }

  String nm = web.hasArg("name") ? web.arg("name") : String("");
  nm.trim();
  if (nm.length() >= sizeof(gCdNameBuf)) { web.send(400, "text/plain", "name too long (<=15 bytes)"); return; }

  String dt = web.hasArg("date") ? web.arg("date") : String("");
  dt.trim();
  if (dt.length() > 0) {
    int y = 0, m = 0, d = 0;
    if (sscanf(dt.c_str(), "%d-%d-%d", &y, &m, &d) != 3 || y < 2020 || y > 2100 ||
        m < 1 || m > 12 || d < 1 || d > 31) {
      web.send(400, "text/plain", "date must be YYYY-MM-DD");
      return;
    }
  }
  if (dt.length() >= sizeof(gCdDateBuf)) { web.send(400, "text/plain", "date too long"); return; }

  snprintf(gCdNameBuf, sizeof(gCdNameBuf), "%s", nm.c_str());
  snprintf(gCdDateBuf, sizeof(gCdDateBuf), "%.10s", dt.c_str());   // 缓冲只有 11 B：YYYY-MM-DD + NUL
  gPayBuf = (uint8_t)pay;
  gCdApply = web.hasArg("apply") ? (web.arg("apply").toInt() != 0) : true;
  gCdReq = true;
  web.send(200, "text/plain", gCdApply ? "已保存：跳到倒计时页" : "已保存：未重画屏幕");
}

// ---------------------------------------------------------------- 存储面板
static uint32_t fsFileSize(const char* p)
{
  if (!SD.exists(p)) return 0;
  File f = SD.open(p, FILE_READ);
  if (!f) return 0;
  uint32_t s = (uint32_t)f.size();
  f.close();
  return s;
}

static uint32_t fsDirSum(const char* dir, int* cnt)
{
  File d = SD.open(dir);
  if (!d || !d.isDirectory()) { if (d) d.close(); return 0; }
  uint32_t sum = 0; int n = 0;
  File e = d.openNextFile();
  while (e) {
    if (!e.isDirectory()) { sum += (uint32_t)e.size(); n++; }
    e.close();
    e = d.openNextFile();
  }
  d.close();
  if (cnt) *cnt = n;
  return sum;
}

// 只在 appTask 里跑：扫目录期间没人碰 SD
static void webFsPrepare()
{
  gFsReq = false;
  gSdTotal = SD.totalBytes();
  gSdUsed  = SD.usedBytes();
  gSdStatAt = millis();

  int fn = 0, qn = 0;
  uint32_t fonts = fsDirSum("/fonts", &fn);
  uint32_t quotes = fsDirSum("/quotes", &qn);
  uint32_t cfgSz = fsFileSize("/config.json");
  uint32_t cache = fsFileSize("/quotes/cache.txt");
  uint32_t logSz = fsFileSize("/boot.log") + fsFileSize("/boot.log.1");

  char t0[24], t1[24];
  snprintf(t0, sizeof(t0), "%llu", (unsigned long long)gSdTotal);
  snprintf(t1, sizeof(t1), "%llu", (unsigned long long)gSdUsed);
  String o = "{\"total\":" + String(t0) + ",\"used\":" + String(t1) + ",\"items\":[";
  o += "{\"n\":\"/config.json\",\"s\":" + String((unsigned long)cfgSz) + "},";
  o += "{\"n\":\"/fonts\",\"s\":" + String((unsigned long)fonts) + ",\"c\":" + String(fn) + "},";
  o += "{\"n\":\"/quotes\",\"s\":" + String((unsigned long)quotes) + ",\"c\":" + String(qn) + "},";
  o += "{\"n\":\"/quotes/cache.txt\",\"s\":" + String((unsigned long)cache) + "},";
  o += "{\"n\":\"/boot.log\",\"s\":" + String((unsigned long)logSz) + "}";
  o += "]}";
  snprintf(gFsJson, sizeof(gFsJson), "%s", o.c_str());
  gFsReady = true;
  Serial.printf("web: fs total=%llu used=%llu fonts=%lu(%d) quotes=%lu(%d)\n",
                (unsigned long long)gSdTotal, (unsigned long long)gSdUsed,
                (unsigned long)fonts, fn, (unsigned long)quotes, qn);
}

static void handleFs()
{
  gFsReady = false;
  gFsReq = true;
  uint32_t t0 = millis();
  while (!gFsReady && millis() - t0 < 6000) { ledTick(); delay(10); }   // 等 appTask，灯照跑
  if (!gFsReady) { web.send(202, "application/json", "{\"items\":null}"); return; }
  web.send(200, "application/json", gFsJson);
}

// 删卡上的文件只能在 appTask 里做：这里置位并等它回话
static void handleLogClear()
{
  gLogClearReq = true;
  uint32_t t0 = millis();
  while (gLogClearReq && millis() - t0 < 4000) { ledTick(); delay(10); }
  web.send(200, "text/plain", gLogClearReq ? "设备忙，稍后再试" : "日志已清空");
}

// ---------------------------------------------------------------- 图片上传（/img）
// 上传直接落盘：SD 走 ESP-IDF VFS FAT，跨任务调用内部有互斥锁，不会和 appTask
// 的字形读取打架（只会互相等一会儿）。先写 .part，收完校验合格才 rename 成 .bmp，
// 这样 imgPick() 永远不会枚举到半截文件。判据和 imgLoad() 一字不差：
// 800x480、未压缩(comp=0)、8 位或 24 位、文件长度正好等于头偏移+像素字节。
#define UP_DIR IMG_DIR          // "/img"，定义在 img75.h

static volatile bool gUpActive = false;
static volatile bool gImgReq = false, gImgReady = false;
static volatile bool gDelReq = false;            // 删除请求（由 appTask 落地）
static String gDelName;
static bool gDelOk = false;
static char gImgJson[2600] = "";

static File   gUpFile;
static String gUpTmp, gUpDst, gUpName;
static uint32_t gUpGot = 0, gUpWant = 0;
static uint8_t gUpHdr[54];
static int  gUpHdrN = 0;
static bool gUpBad = false, gUpSaved = false;

// 收包期间一块 SD 都不碰：整套 BMP 先落在 PSRAM，收完再一次性写盘。
// 否则 appTask 的字形读卡会把 VFS 锁按住好几秒，TCP 窗口一停 readBytes 就返回 0。
#define UP_CAP (400 * 1024)
static uint8_t* gUpBuf = nullptr;

static String upSafeName(const String& raw)
{
  String n;
  int dot = raw.lastIndexOf('.');
  String base = (dot > 0) ? raw.substring(0, dot) : raw;
  for (size_t i = 0; i < base.length() && n.length() < 28; i++) {
    char c = base[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '_' || c == '-') n += c;
  }
  if (!n.length()) n = "img";
  return n + ".bmp";
}

static bool upCheckHeader()
{
  if (gUpHdrN < 54) return false;
  const uint8_t* h = gUpHdr;
  if (h[0] != 'B' || h[1] != 'M') return false;
  uint32_t off  = (uint32_t)h[10] | ((uint32_t)h[11] << 8) | ((uint32_t)h[12] << 16) | ((uint32_t)h[13] << 24);
  uint32_t fsz  = (uint32_t)h[2]  | ((uint32_t)h[3]  << 8) | ((uint32_t)h[4]  << 16) | ((uint32_t)h[5]  << 24);
  int32_t  w    = (int32_t)((uint32_t)h[18] | ((uint32_t)h[19] << 8) | ((uint32_t)h[20] << 16) | ((uint32_t)h[21] << 24));
  int32_t  hh   = (int32_t)((uint32_t)h[22] | ((uint32_t)h[23] << 8) | ((uint32_t)h[24] << 16) | ((uint32_t)h[25] << 24));
  uint16_t bpp  = (uint16_t)(h[28] | (h[29] << 8));
  uint32_t comp = (uint32_t)h[30];
  if (w != SCR_W || (hh != SCR_H && hh != -SCR_H) || comp != 0 || (bpp != 8 && bpp != 24)) return false;
  uint32_t need = off + (uint32_t)SCR_W * (bpp / 8) * SCR_H;
  if (fsz != need) return false;
  gUpWant = need;
  return gUpGot == need;
}

static void upFinish(bool ok)
{
  if (gUpFile) { gUpFile.close(); }
  gUpActive = false;
  gUpSaved = false;
  if (!ok) {
    if (gUpTmp.length() && SD.exists(gUpTmp)) SD.remove(gUpTmp);
    Serial.printf("img up: FAIL %s (%lu/%lu bytes)\n", gUpTmp.c_str(),
                  (unsigned long)gUpGot, (unsigned long)gUpWant);
    return;
  }
  // 校验通过才落盘：一次写完，避免边收边写被 appTask 的读卡拖断
  SD.remove(gUpTmp);
  File f = SD.open(gUpTmp, FILE_WRITE);
  if (!f) {
    Serial.printf("img up: open FAIL %s\n", gUpTmp.c_str());
    return;
  }
  size_t wr = f.write(gUpBuf, gUpGot);
  f.close();
  if (wr != gUpGot) {
    Serial.printf("img up: write short %lu/%lu\n", (unsigned long)wr, (unsigned long)gUpGot);
    SD.remove(gUpTmp);
    return;
  }
  SD.remove(gUpDst);                       // 同名覆盖
  if (SD.rename(gUpTmp, gUpDst)) {
    gUpSaved = true;
    Serial.printf("img up: %s ok %lu bytes\n", gUpDst.c_str(), (unsigned long)gUpGot);
  } else {
    Serial.printf("img up: rename FAIL %s\n", gUpDst.c_str());
    SD.remove(gUpTmp);
  }
}

static void handlePutData()
{
  // 只走 raw body（Content-Type 不是 multipart 时 WebServer 走 raw 分支，
  // 1436 B 一块直接 readBytes 出来，比逐字节解析 multipart 快一个数量级）。
  if (!web.hasRaw()) return;
  HTTPRaw& r = web.raw();
  if (r.status == RAW_START) {
    gUpActive = true; gUpBad = false; gUpSaved = false;
    gUpGot = 0; gUpHdrN = 0; gUpWant = 0;
    if (!gUpBuf) gUpBuf = (uint8_t*)heap_caps_malloc(UP_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!gUpBuf) { gUpBad = true; Serial.println("img up: no psram buffer"); }
    web.client().setTimeout(3000);         // 收包期间给足 TCP 等待，别 1 s 就判死
    String nm = web.hasHeader("X-Name") ? web.header("X-Name") : String("");
    gUpName = upSafeName(nm);
    gUpTmp = String(UP_DIR) + "/" + gUpName + ".part";
    gUpDst = String(UP_DIR) + "/" + gUpName;
  } else if (r.status == RAW_WRITE) {
    if (gUpBuf && !gUpBad) {
      size_t n = r.currentSize;
      if (gUpGot + n > UP_CAP) { gUpBad = true; }
      else { memcpy(gUpBuf + gUpGot, r.buf, n); gUpGot += n; }
    }
  } else if (r.status == RAW_END) {
    bool ok = false;
    if (!gUpBad && gUpBuf && gUpGot) {
      gUpHdrN = gUpGot < 54 ? (int)gUpGot : 54;
      memcpy(gUpHdr, gUpBuf, gUpHdrN);
      ok = upCheckHeader();
    }
    upFinish(ok);
  } else {
    upFinish(false);                       // ABORTED
  }
}

static void handlePutDone()
{
  if (!gUpSaved) {
    char b[110];
    snprintf(b, sizeof(b), "reject %lu/%lu bytes (need 800x480 8/24bit uncompressed BMP)",
             (unsigned long)gUpGot, (unsigned long)gUpWant);
    web.send(400, "text/plain", b);
    return;
  }
  char b[96];
  snprintf(b, sizeof(b), "ok %s %lu bytes", gUpName.c_str(), (unsigned long)gUpGot);
  web.send(200, "text/plain", b);
}

// 只在 appTask 里扫 /img，结果给网页
static void webImgPrepare()
{
  gImgReq = false;
  if (gDelReq) {                                 // 删除也在这里做，SD 只在 appTask 里碰
    gDelReq = false;
    String p = String(UP_DIR) + "/" + gDelName;
    gDelOk = SD.exists(p) && SD.remove(p);
    Serial.printf("web: del %s -> %d\n", p.c_str(), (int)gDelOk);
  }
  File d = SD.open(UP_DIR);
  String items;
  int n = 0;
  uint64_t sum = 0;
  if (d && d.isDirectory()) {
    for (File e = d.openNextFile(); e; e = d.openNextFile()) {
      if (!e.isDirectory()) {
        String nm = imgBaseName(e.name());
        if (imgIsBmp(nm) && n < 40) {
          if (n) items += ",";
          items += "{\"n\":\"" + nm + "\",\"s\":" + String((unsigned long)e.size()) + "}";
          sum += e.size();
          n++;
        }
      }
      e.close();
    }
    d.close();
  }
  String fix = String(gImgForce);                     // 当前固定显示的那张，空 = 随机
  fix.replace("\"", "_"); fix.replace("\\", "_");
  // 屏上此刻是哪张（只有停在图片页时才有意义）；网页拿它给墙上那张打“屏上”标
  String cur = (gPageVis == PAGE_IMG) ? gImgLast : String("");
  cur.replace("\"", "_"); cur.replace("\\", "_");
  String o = "{\"n\":" + String(n) + ",\"used\":" + String((unsigned long long)sum) +
             ",\"fix\":\"" + fix + "\",\"cur\":\"" + cur + "\",\"cast\":" + String(cfg.imgOn ? 1 : 0) +
             ",\"every\":" + String((unsigned)cfg.imgEvery) +
             ",\"items\":[" + items + "]}";
  snprintf(gImgJson, sizeof(gImgJson), "%s", o.c_str());
  gImgReady = true;
  Serial.printf("web: img %d bmp, %llu bytes\n", n, (unsigned long long)sum);
}

static void handleImgList()
{
  gImgReady = false;
  gImgReq = true;
  uint32_t t0 = millis();
  while (!gImgReady && millis() - t0 < 6000) { ledTick(); delay(10); }
  if (!gImgReady) { web.send(202, "application/json", "{\"items\":null}"); return; }
  web.send(200, "application/json", gImgJson);
}

static void handleImgDel()
{
  String nm = web.hasArg("name") ? web.arg("name") : String("");
  nm.replace("\\", ""); nm.replace("/", "");
  if (!imgIsBmp(nm) || nm.length() > 40) { web.send(400, "text/plain", "bad name"); return; }
  gDelName = nm;
  gDelOk = false;
  gImgReady = false;
  gDelReq = true;
  gImgReq = true;
  uint32_t t0 = millis();
  while (!gImgReady && millis() - t0 < 6000) { ledTick(); delay(10); }
  if (!gImgReady) { web.send(202, "text/plain", "板子忙，稍后再删"); return; }
  char b[80];
  snprintf(b, sizeof(b), "%s %s", gDelOk ? "已删除" : "删除失败", nm.c_str());
  web.send(200, "text/plain; charset=utf-8", b);
}

// 图片页显示哪张：固定某张（写 gImgForce，掉电前一直有效）或切回随机
static void handleFix()
{
  String v = web.hasArg("name") ? web.arg("name") : String("");
  v.trim();
  v.replace("\\", ""); v.replace("/", "");
  if (v.length() == 0 || v == "0") {
    gImgForce[0] = 0;
    web.send(200, "text/plain; charset=utf-8", "已切回随机");
    return;
  }
  if (!imgIsBmp(v) || v.length() > 31) { web.send(400, "text/plain; charset=utf-8", "bad name"); return; }
  strncpy(gImgForce, v.c_str(), 31);
  gImgForce[31] = 0;
  char b[80];
  snprintf(b, sizeof(b), "已固定 %s", gImgForce);
  web.send(200, "text/plain; charset=utf-8", b);
}

// 显示模式：info = 信息轮播，frame = 电子相框。两者互斥，切了立刻生效。
// 图像正在推的 53 秒里不硬中断（会花屏），只是把目标模式记下来，推完这轮自然切过去。
static void handleCast()
{
  bool wasFrame = cfg.imgOn && !cfg.infoOn;
  bool changed = false;
  if (web.hasArg("mode")) {
    String m = web.arg("mode");
    bool frame;
    if (m == "frame") frame = true;
    else if (m == "info") frame = false;
    else { web.send(400, "text/plain", "mode = info|frame"); return; }
    cfg.infoOn = !frame;
    cfg.imgOn  =  frame;
    if (frame) {
      gImgNow = true;                    // 立刻出一张，别让人等满一个间隔
      if (web.hasArg("next")) gImgForce[0] = 0;
      page = PAGE_IMG;
    } else {
      page = firstPage();                // 回到第一张参与轮播的页
      dropPrefetch();
    }
    changed = true;
  } else {                               // 兼容旧参数（脚本里还在用 /api/cast?on=）
    if (web.hasArg("info")) {
      bool on = web.arg("info").toInt() != 0;
      if (on) { cfg.infoOn = true; cfg.imgOn = false; page = firstPage(); }
      changed = true;
    }
    if (web.hasArg("img") || web.hasArg("on")) {
      String v = web.hasArg("img") ? web.arg("img") : web.arg("on");
      bool on = v.toInt() != 0;
      if (on) { cfg.imgOn = true; cfg.infoOn = false; gImgNow = true; page = PAGE_IMG; }
      changed = true;
    }
  }
  if (changed) {
    cfgPageModeFix();
    skipWait = true;                     // 正在停留的那一页立刻让位
    gTurnSaveReq = true;
    dropPrefetch();
    // 真换了模式才要一次整屏全刷；重发同一个 mode 不该平白闪 26 秒
    if (wasFrame != (cfg.imgOn && !cfg.infoOn)) gModeFlush = true;
  }
  char b[96];
  snprintf(b, sizeof(b), "%s（信息 %s · 相框 %s）",
           cfg.imgOn ? "电子相框" : "信息轮播",
           cfg.infoOn ? "开" : "关", cfg.imgOn ? "开" : "关");
  web.send(200, "text/plain; charset=utf-8", b);
}

// 信息轮播参与页：mask 的 bit0..bit5 对应天气..热点，至少一位为 1
static void handlePages()
{
  int m = web.hasArg("mask") ? web.arg("mask").toInt() : 0;
  if (m <= 0 || (m & 0x3F) == 0) { web.send(400, "text/plain; charset=utf-8", "mask 至少留一页"); return; }
  cfg.pageMask = (uint8_t)(m & 0x3F);
  // 当前页要是刚被取消勾选，立刻挪到下一个还开着的页
  if (!pageOn(page)) { page = firstPage(); skipWait = true; }
  dropPrefetch();
  gTurnSaveReq = true;
  char b[80];
  snprintf(b, sizeof(b), "参与 %d 页（%u）", __builtin_popcount(cfg.pageMask), (unsigned)cfg.pageMask);
  web.send(200, "text/plain; charset=utf-8", b);
}

// 图片轮播间隔（秒）；换了间隔就从现在起重新计时
static void handleImgEvery()
{
  int s = web.hasArg("sec") ? web.arg("sec").toInt() : 0;
  if (s < 30 || s > 86400) { web.send(400, "text/plain", "sec must be 30..86400"); return; }
  cfg.imgEvery = (uint16_t)s;
  gImgAt = millis();
  gTurnSaveReq = true;
  char b[48];
  snprintf(b, sizeof(b), "图片间隔 %d 秒", s);
  web.send(200, "text/plain; charset=utf-8", b);
}

// ---------------------------------------------------------------- 缩略图墙
// 网页的 /img 列表光看文件名认不出图（02_gojo / 10_bobpatch 只能靠记）。
// 这里出 160x96 8 位灰度 BMP：只 seek 读要用的 96 行，不读整张 385 KB。
// 拉伸口径和 imgLoad 一字不差——用这 15360 个样本估 2%/99% 分位，按 24 个中点分档，
// 再拿 IMG_REF 还原灰度，所以缩略图就是上屏效果。
#define TH_W 160
#define TH_H 96
static uint8_t* gThFile = nullptr;      // 1078 头 + 15360 像素，PSRAM

static void handleThumb()
{
  String nm = web.hasArg("name") ? web.arg("name") : String("");
  nm.replace("\\", ""); nm.replace("/", "");
  if (!imgIsBmp(nm) || nm.length() > 40) { web.send(400, "text/plain", "bad name"); return; }

  File f = SD.open(String(IMG_DIR) + "/" + nm, FILE_READ);
  if (!f) { web.send(404, "text/plain", "no file"); return; }

  uint8_t hdr[54];
  if (f.read(hdr, 54) != 54) { f.close(); web.send(400, "text/plain", "short header"); return; }
  uint32_t off  = (uint32_t)hdr[10] | ((uint32_t)hdr[11] << 8) | ((uint32_t)hdr[12] << 16) | ((uint32_t)hdr[13] << 24);
  int32_t  w    = (int32_t)((uint32_t)hdr[18] | ((uint32_t)hdr[19] << 8) | ((uint32_t)hdr[20] << 16) | ((uint32_t)hdr[21] << 24));
  int32_t  hh   = (int32_t)((uint32_t)hdr[22] | ((uint32_t)hdr[23] << 8) | ((uint32_t)hdr[24] << 16) | ((uint32_t)hdr[25] << 24));
  uint16_t bpp  = (uint16_t)(hdr[28] | (hdr[29] << 8));
  uint32_t comp = (uint32_t)hdr[30];
  if (w != IMG_W || (hh != IMG_H && hh != -IMG_H) || comp != 0 || (bpp != 8 && bpp != 24)) {
    f.close(); web.send(400, "text/plain", "unsupported bmp"); return;
  }

  const uint32_t rowB = (uint32_t)w * (bpp / 8);
  const uint32_t tot  = (uint32_t)TH_W * TH_H;

  if (!gThFile) {
    gThFile = (uint8_t*)heap_caps_malloc(1078 + tot, MALLOC_CAP_SPIRAM);
    if (!gThFile) { f.close(); web.send(507, "text/plain", "no psram"); return; }
  }
  uint8_t* g = gThFile + 1078;           // 先放原始灰度，后面原地换成 REF 灰度

  static uint8_t pal[256];               // 8 位图的调色板未必是灰阶，按分量算亮度
  if (bpp == 8) {
    f.seek(54);
    for (int i = 0; i < 256; i++) {
      uint8_t q[4] = {0, 0, 0, 0};
      f.read(q, 4);
      pal[i] = (uint8_t)(((uint32_t)q[2] * 30 + (uint32_t)q[1] * 59 + (uint32_t)q[0] * 11) / 100);
    }
  }

  static uint32_t hist[256];
  static uint8_t  row8[IMG_W];
  static uint8_t  row24[IMG_W * 3];
  memset(hist, 0, sizeof(hist));
  const String path = String(IMG_DIR) + "/" + nm;
  for (int ty = 0; ty < TH_H; ty++) {
    int sy = ty * IMG_H / TH_H;                     // 0,5,10,…,475
    int fy = (hh > 0) ? (IMG_H - 1 - sy) : sy;      // 正高度 = 底行在前
    // SD 偶发读失败（和 appTask 的字形读卡抢卡时见过）不能直接 500，重开文件再来一次
    uint8_t* row = g + (size_t)ty * TH_W;
    bool okRow = false;
    for (int att = 0; att < 4 && !okRow; att++) {
      if (f.seek(off + (uint32_t)fy * rowB)) {
        if (bpp == 8) okRow = (f.read(row8, rowB) == (int)rowB);
        else          okRow = (f.read(row24, rowB) == (int)rowB);
      }
      if (!okRow) {
        Serial.printf("thumb: row %d %s (att %d)\n", fy, f ? "short" : "no file", att + 1);
        f.close();
        delay(20);
        f = SD.open(path, FILE_READ);
        if (!f) { web.send(500, "text/plain", "reopen fail"); return; }
      }
    }
    if (!okRow) { f.close(); web.send(500, "text/plain", "read fail"); return; }
    if (bpp == 8) {
      for (int tx = 0; tx < TH_W; tx++) { uint8_t v = pal[row8[tx * 5]]; row[tx] = v; hist[v]++; }
    } else {
      for (int tx = 0; tx < TH_W; tx++) {
        const uint8_t* p = row24 + (size_t)tx * 15;
        uint8_t v = (uint8_t)(((uint32_t)p[2] * 30 + (uint32_t)p[1] * 59 + (uint32_t)p[0] * 11) / 100);
        row[tx] = v; hist[v]++;
      }
    }
  }
  f.close();

  uint32_t c2 = tot * 2 / 100, c99 = tot * 99 / 100;
  uint32_t acc = 0; int lo8 = 0, hi8 = 255; bool gotLo = false;
  for (int v = 0; v < 256; v++) {
    acc += hist[v];
    if (!gotLo && acc >= c2) { lo8 = v; gotLo = true; }
    if (acc >= c99) { hi8 = v; break; }
  }
  if (hi8 <= lo8) { lo8 = 0; hi8 = 255; }

  static uint8_t lut[256];
  for (int v = 0; v < 256; v++) {
    float L = ((float)v - (float)lo8) / (float)(hi8 - lo8);
    if (L < 0) L = 0;
    if (L > 1) L = 1;
    int lv = 0;
    for (int i = 0; i < 24; i++) if (L >= (IMG_REF[i] + IMG_REF[i + 1]) * 0.5f) lv = i + 1;
    lut[v] = (lv >= 24) ? 255 : (uint8_t)(IMG_REF[lv] * 255.0f + 0.5f);
  }
  for (uint32_t i = 0; i < tot; i++) g[i] = lut[g[i]];

  // 就地上下翻：BMP 正高度要求底行在前（g 是图上缘在前）
  for (int a = 0, z = TH_H - 1; a < z; a++, z--) {
    uint8_t* pa = g + (size_t)a * TH_W;
    uint8_t* pz = g + (size_t)z * TH_W;
    for (int i = 0; i < TH_W; i++) { uint8_t t = pa[i]; pa[i] = pz[i]; pz[i] = t; }
  }

  const uint32_t off2 = 1078;
  const uint32_t fsz  = off2 + tot;
  uint8_t* b = gThFile;
  memset(b, 0, off2);
  auto p32 = [](uint8_t* p, uint32_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF; };
  auto p16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
  b[0] = 'B'; b[1] = 'M';
  p32(b + 2, fsz); p32(b + 10, off2); p32(b + 14, 40);
  p32(b + 18, TH_W); p32(b + 22, TH_H);
  p16(b + 26, 1); p16(b + 28, 8); p32(b + 34, tot);
  p32(b + 38, 2835); p32(b + 42, 2835); p32(b + 46, 256); p32(b + 50, 0);
  for (int i = 0; i < 256; i++) { b[54 + i * 4] = i; b[55 + i * 4] = i; b[56 + i * 4] = i; b[57 + i * 4] = 0; }

  web.setContentLength(fsz);
  web.send(200, "image/bmp", "");
  web.sendContent((const char*)b, fsz);
}

// ---------------------------------------------------------------- WiFi
static void handleWifiScan()
{
  int n = WiFi.scanNetworks(false, true);      // 同步扫，约 3 s；loopTask 卡这一会儿无妨
  if (n < 0) n = 0;
  String o = "[";
  int cnt = 0;
  for (int i = 0; i < n && cnt < 25; i++) {
    String ss = WiFi.SSID(i);
    if (ss.length() == 0) continue;
    String safe;
    for (size_t k = 0; k < ss.length(); k++) {
      char c = ss[k];
      if (c == '"' || c == '\\') continue;
      safe += c;
    }
    if (safe.length() == 0) continue;
    if (cnt) o += ",";
    o += "{\"ssid\":\"" + safe + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
         ",\"enc\":" + String(WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? 0 : 1) + "}";
    cnt++;
  }
  o += "]";
  WiFi.scanDelete();
  web.send(200, "application/json", o);
}

static void handleWifiConnect()
{
  String s = web.hasArg("ssid") ? web.arg("ssid") : String("");
  String p = web.hasArg("pass") ? web.arg("pass") : String("");
  s.trim();
  if (s.length() == 0 || s.length() >= sizeof(cfg.ssid)) { web.send(400, "text/plain", "ssid 1..32 bytes"); return; }
  if (p.length() >= sizeof(cfg.pass)) { web.send(400, "text/plain", "pass too long"); return; }
  if (s == String(cfg.ssid) && p == String(cfg.pass)) { web.send(200, "text/plain", "配置没变，不重启"); return; }

  snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", s.c_str());
  snprintf(cfg.pass, sizeof(cfg.pass), "%s", p.c_str());
  gWifiSaveReq = true;                          // 落盘 + 重启交给 appTask
  web.send(200, "text/plain", "已保存：" + s + "，设备正在重启，约 15 秒后重新访问");
}

// ---------------------------------------------------------------- appTask 侧落地
// appTask 在每帧开头调用：解析城市、回写 config.json、跳页刷新
static void webApplyPending()
{
  if (millis() - gSdStatAt > 10000) {           // SD 用量定期刷新，省得每个网页请求都碰卡
    gSdStatAt = millis();
    gSdTotal = SD.totalBytes();
    gSdUsed  = SD.usedBytes();
  }

  if (gFsReq) webFsPrepare();
  if (gImgReq) webImgPrepare();
  if (gLogClearReq) { gLogClearReq = false; sdClearLog(); }
  if (gTurnSaveReq) { gTurnSaveReq = false; cfgSaveSd(); }

  if (gCityReq) {
    gCityReq = false;
    float lat = cfg.lat, lon = cfg.lon;
    if (WiFi.status() != WL_CONNECTED) wifiJoin(10);
    if (geocodeCity(gCityBuf, lat, lon)) {
      snprintf(cfg.city, sizeof(cfg.city), "%s", gCityBuf);
      cfg.lat = lat;
      cfg.lon = lon;
      lastWx = 0;                       // 强制下次进天气页重新拉
      wxFresh = false;                  // lastWx=0 在开机 10 分钟内骗不过 TTL，这个才稳
      wxFailAt = 0;                     // 上一次失败也别拦住这次
      bool ok = cfgSaveSd();
      dropPrefetch();                   // 天气页内容变了，旧预渲染帧不能再顶上来
      if (gCityApply) {
        page = 0;                       // 直接跳到天气页看结果
        skipWait = true;
      }
      Serial.printf("web: city=%s lat=%.2f lon=%.2f saved=%d apply=%d\n",
                    cfg.city, lat, lon, (int)ok, (int)gCityApply);
    } else {
      Serial.println("web: geocode FAIL, city unchanged");
    }
  }
  if (gCdReq) {
    gCdReq = false;
    cfg.payday = gPayBuf;
    snprintf(cfg.cdName, sizeof(cfg.cdName), "%s", gCdNameBuf);
    snprintf(cfg.cdDate, sizeof(cfg.cdDate), "%s", gCdDateBuf);
    bool ok = cfgSaveSd();
    dropPrefetch();                     // 倒计时页内容变了
    if (gCdApply) {                     // 只保存就不动屏，避免改一半就把屏刷一遍
      page = 3;
      skipWait = true;
    }
    Serial.printf("web: payday=%u cd=%s %s saved=%d apply=%d\n",
                  (unsigned)cfg.payday, cfg.cdName, cfg.cdDate, (int)ok, (int)gCdApply);
  }
  if (gWifiSaveReq) {
    gWifiSaveReq = false;
    bool ok = cfgSaveSd();
    Serial.printf("web: wifi ssid=%s saved=%d, restarting\n", cfg.ssid, (int)ok);
    delay(1200);                        // 让 HTTP 响应先发出去，appTask 卡住不影响 loopTask
    ESP.restart();
  }
}

static void handlePage()
{
  int n = web.hasArg("n") ? web.arg("n").toInt() : 0;
  if (n < 1 || n > PAGE_COUNT) { web.send(400, "text/plain", "n out of range"); return; }
  if (web.hasArg("img")) {                    // 调试：强制图片页出指定那张
    String v = web.arg("img");
    if (v.length() == 0 || v == "0") gImgForce[0] = 0;
    else { strncpy(gImgForce, v.c_str(), 31); gImgForce[31] = 0; }
  }
  page = n - 1;
  skipWait = true;
  // 相框模式（appLoop 的模式一分支）平时只认 imgDue()，不看 page / gImgForce：
  // 点播一张图就等于“现在就要出一张”，用 gImgNow 显式通知它一次。
  // （不要用 gImgAt = 0 伪造到期：那要 millis() 大于一个 img_every 才成立，
  //  开机不足 10 分钟时点了没有任何反应。）
  if (cfg.imgOn && !cfg.infoOn) gImgNow = true;
  char buf[40];
  snprintf(buf, sizeof(buf), "jump -> %s", PAGE_NAMES[page]);
  web.send(200, "text/plain", buf);
}

static void handleTurn()
{
  int s = web.hasArg("sec") ? web.arg("sec").toInt() : 0;
  if (s < 30 || s > 3600) { web.send(400, "text/plain", "sec must be 30..3600"); return; }
  cfg.turn = s;
  gTurnSaveReq = true;                  // appTask 里写进 /config.json，重启不丢
  char buf[48];
  snprintf(buf, sizeof(buf), "turn=%d s (saved)", s);
  web.send(200, "text/plain", buf);
}

static void handleRefresh()
{
  dropPrefetch();                       // 不留旧帧，否则"刷新"会拿预渲染的旧内容顶上去
  wxFresh = false;                      // 天气也真刷一遍，不是拿 10 分钟内的旧值重画
  wxFailAt = 0;
  skipWait = true;
  web.send(200, "text/plain", "redraw");
}

static void handleMarket()
{
  bool live = web.hasArg("live") ? (web.arg("live").toInt() != 0) : !gForceLive;
  gForceLive = live;
  web.send(200, "text/plain", live ? "行情：实时" : "行情：缓存");
}

static void handleQuoteClear()
{
  gQuoteClearReq = true;          // 真正的删文件留给 appTask，别在 Web 线程动 SD
  web.send(200, "text/plain", "金句缓存清空中");
}

static void handleLed()
{
  if (web.hasArg("bright")) {
    int v = web.arg("bright").toInt();
    if (v < 0 || v > 255) { web.send(400, "text/plain", "bright 0..255"); return; }
    gLedBright = (uint8_t)v;      // ledTick 下一拍就用新值
    gLedRefreshReq = true;
    char buf[32];
    snprintf(buf, sizeof(buf), "bright=%d", v);
    web.send(200, "text/plain", buf);
    return;
  }
  String c = web.hasArg("color") ? web.arg("color") : String("");
  if (c == "auto") { ledAutoReq(); web.send(200, "text/plain", "灯：自动"); return; }
  int r = 0, g = 0, b = 0;
  if (sscanf(c.c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
    ledManualColor((uint8_t)constrain(r, 0, 255), (uint8_t)constrain(g, 0, 255), (uint8_t)constrain(b, 0, 255));
    web.send(200, "text/plain", "灯：固定色");
    return;
  }
  web.send(400, "text/plain", "use color=r,g,b or color=auto");
}

static void handleRoot()
{
  web.send_P(200, "text/html", WEB_HTML);
}

static void webBegin()
{
  if (!gShotBuf) gShotBuf = (uint8_t*)heap_caps_malloc(SHOT_BYTES, MALLOC_CAP_SPIRAM);
  if (gShotBuf) memset(gShotBuf, 0xFF, SHOT_BYTES);   // 首帧没抓到时先给一张白纸
  gSdTotal = SD.totalBytes();
  gSdUsed  = SD.usedBytes();
  gSdStatAt = millis();
  static const char* upKeys[] = {"X-Name"};
  web.collectHeaders(upKeys, 1);
  web.on("/", handleRoot);
  web.on("/api/state", handleState);
  web.on("/api/shot", handleShot);
  web.on("/api/page", handlePage);
  web.on("/api/refresh", handleRefresh);
  web.on("/api/turn", handleTurn);
  web.on("/api/market", handleMarket);
  web.on("/api/quote/clear", handleQuoteClear);
  web.on("/api/led", handleLed);
  web.on("/api/city", handleCity);
  web.on("/api/cd", handleCd);
  web.on("/api/wifi/scan", handleWifiScan);
  web.on("/api/wifi/connect", handleWifiConnect);
  web.on("/api/fs", handleFs);
  web.on("/api/img", handleImgList);
  web.on("/api/del", handleImgDel);
  web.on("/api/fix", handleFix);
  web.on("/api/cast", handleCast);
  web.on("/api/pages", handlePages);
  web.on("/api/imgevery", handleImgEvery);
  web.on("/api/thumb", handleThumb);
  web.on("/api/put", HTTP_POST, handlePutDone, handlePutData);
  web.on("/api/log/clear", handleLogClear);
  web.onNotFound([]() { web.send(404, "text/plain", "404"); });
  web.begin();
  Serial.printf("web: http://%s/ shot=%s heap=%u\n",
                WiFi.localIP().toString().c_str(),
                gShotBuf ? "psram ok" : "FAIL",
                (unsigned)ESP.getFreeHeap());
}

static void webTick()
{
  web.handleClient();
}
