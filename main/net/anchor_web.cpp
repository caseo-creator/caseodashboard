#include "anchor_web.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace {

constexpr int kTrackMax = 1440;  // = kAnchorTrackLen (anchor.h)

SemaphoreHandle_t g_lock = nullptr;
AnchorWebInfo g_info = {};
EXT_RAM_BSS_ATTR float g_track[kTrackMax][2];  // oldest first
int g_track_n = 0;

struct Lock {
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

// Page: everything is drawn by the browser from /mouillage.json.
const char kPage[] = R"HTML(<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Ca&eacute;o - mouillage</title>
<style>
body{font-family:sans-serif;margin:0;padding:12px;background:#0e1a22;color:#e8eef2;max-width:640px;margin:auto}
h2{margin:4px 0 8px;font-size:20px}#st{padding:10px;border-radius:8px;font-weight:bold;font-size:18px;margin-bottom:10px}
.ok{background:#1d4d2e}.al{background:#8a1c1c;animation:b 1s infinite}.off{background:#2a3a46}.wa{background:#7a5a12}
@keyframes b{50%{background:#c22}}canvas{width:100%;aspect-ratio:1;background:#132430;border-radius:8px;display:block}
table{width:100%;border-collapse:collapse;margin-top:10px}td{padding:6px 4px;border-bottom:1px solid #22343f}
td:first-child{color:#9ab}td:last-child{text-align:right;font-weight:bold}a{color:#7cc4ff}small{color:#9ab}
</style></head><body><h2>Ca&eacute;o &mdash; mouillage</h2><div id=st class=off>Chargement&hellip;</div>
<canvas id=c></canvas><table id=t></table>
<p><small id=u></small></p><p><small><a href="/">R&eacute;glages des alertes</a></small></p>
<script>
let last=0,j=null;
const f=(v,d,u)=>v==null?'&mdash;':v.toFixed(d)+(u||''),M=v=>v==null?'&mdash;':v>=10000?(v/1000).toFixed(1)+' km':v.toFixed(0)+' m';
function dur(s){if(s==null)return'inconnue (red&eacute;marrage)';const h=Math.floor(s/3600),m=Math.floor(s%3600/60);return h?h+' h '+String(m).padStart(2,'0'):m+' min'}
function pos(a,o){if(a==null)return'&mdash;';const g=(x,p,n)=>{const d=Math.abs(x);return Math.floor(d)+'&deg;'+(d%1*60).toFixed(3)+"' "+(x<0?n:p)};return g(a,'N','S')+'<br>'+g(o,'E','W')}
function carte(a,o){return a==null?'':'<br><a href="https://maps.google.com/?q='+a.toFixed(6)+','+o.toFixed(6)+'">carte</a>'}
function step(v){const e=Math.pow(10,Math.floor(Math.log10(v/4)));for(const m of[1,2,2.5,5,10])if(v/(m*e)<=4)return Math.max(m*e,5);return 10*e}
function draw(){
 const c=document.getElementById('c'),d=window.devicePixelRatio||1,W=c.clientWidth;c.width=W*d;c.height=W*d;
 const x=c.getContext('2d');x.scale(d,d);const C=W/2;if(!j||j.st==0){x.fillStyle='#9ab';x.font='16px sans-serif';x.textAlign='center';x.fillText('Mouillage non armé',C,C);return}
 let ext=j.r*1.2;for(const p of j.t)ext=Math.max(ext,Math.hypot(p[0],p[1])*1.1);if(j.boat)ext=Math.max(ext,Math.hypot(j.boat[0],j.boat[1])*1.1);
 const k=(C-14)/ext,X=e=>C+e*k,Y=n=>C-n*k,s=step(ext);
 x.strokeStyle='#2c4352';x.fillStyle='#6f8796';x.font='11px sans-serif';x.lineWidth=1;x.setLineDash([3,4]);
 for(let r=s;r<ext&&r<5*s;r+=s){x.beginPath();x.arc(C,C,r*k,0,7);x.stroke();x.fillText(M(r),C+3,C-r*k-3)}
 x.setLineDash([]);x.strokeStyle=j.st==2?'#ff4d4d':'#4fc37a';x.lineWidth=2;x.beginPath();x.arc(C,C,j.r*k,0,7);x.stroke();
 const t=j.t,n=t.length;x.lineWidth=2;for(let i=1;i<n;i++){x.strokeStyle='rgba(124,196,255,'+(0.15+0.85*i/n).toFixed(2)+')';x.beginPath();x.moveTo(X(t[i-1][0]),Y(t[i-1][1]));x.lineTo(X(t[i][0]),Y(t[i][1]));x.stroke()}
 x.fillStyle='#e8eef2';x.font='18px sans-serif';x.textAlign='center';x.textBaseline='middle';x.fillText('⚓',C,C);
 x.font='bold 13px sans-serif';x.fillText('N',C,10);
 if(j.boat){const bx=X(j.boat[0]),by=Y(j.boat[1]);if(j.hdg!=null){const a=j.hdg*Math.PI/180;x.strokeStyle='#ffd24d';x.lineWidth=2;x.beginPath();x.moveTo(bx,by);x.lineTo(bx+18*Math.sin(a),by-18*Math.cos(a));x.stroke()}
  x.fillStyle=j.st==2?'#ff4d4d':'#ffd24d';x.beginPath();x.arc(bx,by,6,0,7);x.fill()}
}
function show(){
 const st=document.getElementById('st');let cl='ok',tx='Surveillance armée';
 if(j.st==0){cl='off';tx='Mouillage non armé'}else if(j.st==2){cl='al';tx=j.gps?'ALARME : GPS PERDU':'ALARME : DÉRAPAGE'}else if(j.sil){cl='wa';tx='Alarme acquittée (en attente)'}
 if(j.demo)tx='[DÉMO] '+tx;st.className=cl;st.textContent=tx;
 const r=[];if(j.st){r.push(['Distance &agrave; l\'ancre',M(j.d)+(j.pos?'':' (GPS ?)')],['Rayon',f(j.r,0,' m')],['Distance max',M(j.max)],
  ['Rel&egrave;vement depuis l\'ancre',f(j.b,0,'&deg;')],['Dur&eacute;e',dur(j.age)])}
 r.push(['Fond',f(j.depth,1,' m')],['TWS / TWD',f(j.tws,0,' nd')+' / '+f(j.twd,0,'&deg;')],['AWS',f(j.aws,0,' nd')],['SOG',f(j.sog,1,' nd')],['HDG',f(j.hdg,0,'&deg;')],
  ['Bateau',pos(j.blat,j.blon)+carte(j.blat,j.blon)]);
 if(j.st)r.push(['Ancre',pos(j.lat,j.lon)+carte(j.lat,j.lon)]);
 document.getElementById('t').innerHTML=r.map(a=>'<tr><td>'+a[0]+'</td><td>'+a[1]+'</td></tr>').join('');draw()}
async function load(){try{const q=await fetch('/mouillage.json',{cache:'no-store'});j=await q.json();last=Date.now();show()}catch(e){}}
setInterval(()=>{const a=last?Math.round((Date.now()-last)/1000):null;document.getElementById('u').innerHTML=a==null?'Carte injoignable':a>15?'<b style="color:#ff6b6b">Pas de nouvelles depuis '+a+' s</b>':'Mis &agrave; jour il y a '+a+' s'},1000);
setInterval(load,5000);load();window.addEventListener('resize',draw);
</script></body></html>)HTML";

EXT_RAM_BSS_ATTR char g_json[kTrackMax * 24 + 1024];

struct Out {
  char *p;
  size_t n, cap;
  void add(const char *fmt, ...) {
    if (n >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const int w = vsnprintf(p + n, cap - n, fmt, ap);
    va_end(ap);
    if (w > 0) n = n + (size_t)w < cap ? n + (size_t)w : cap;
  }
  void num(const char *key, float v, int dec) {
    if (isnan(v)) add(",\"%s\":null", key);
    else add(",\"%s\":%.*f", key, dec, (double)v);
  }
};

esp_err_t onPage(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, kPage, sizeof(kPage) - 1);
}

esp_err_t onJson(httpd_req_t *req) {
  Out o = {g_json, 0, sizeof(g_json)};
  {
    Lock l;
    const AnchorWebInfo &i = g_info;
    o.add("{\"st\":%u,\"sil\":%d,\"gps\":%d,\"pos\":%d,\"demo\":%d", i.state, i.silenced, i.gps_lost, i.pos_ok,
          i.demo);
    o.add(",\"lat\":%.7f,\"lon\":%.7f", i.lat, i.lon);
    if (i.pos_ok) o.add(",\"blat\":%.7f,\"blon\":%.7f", i.boat_lat, i.boat_lon);
    else o.add(",\"blat\":null,\"blon\":null");
    o.num("r", i.radius_m, 0);
    o.num("d", i.dist_m, 1);
    o.num("b", i.bearing, 0);
    o.num("max", i.max_dist_m, 1);
    if (i.armed_s == UINT32_MAX) o.add(",\"age\":null");
    else o.add(",\"age\":%u", (unsigned)i.armed_s);
    o.num("tws", i.tws, 1);
    o.num("twd", i.twd, 0);
    o.num("aws", i.aws, 1);
    o.num("depth", i.depth, 1);
    o.num("sog", i.sog, 1);
    o.num("cog", i.cog, 0);
    o.num("hdg", i.hdg, 0);
    if (i.state != 0 && i.pos_ok) {
      const float b = i.bearing * (float)M_PI / 180.0f;
      o.add(",\"boat\":[%.1f,%.1f]", (double)(i.dist_m * sinf(b)), (double)(i.dist_m * cosf(b)));
    } else {
      o.add(",\"boat\":null");
    }
    o.add(",\"t\":[");
    for (int k = 0; k < g_track_n; k++)
      o.add("%s[%.1f,%.1f]", k ? "," : "", (double)g_track[k][0], (double)g_track[k][1]);
    o.add("]}");
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, g_json, (ssize_t)o.n);
}

}  // namespace

void AnchorWeb_Init() {
  if (g_lock == nullptr) g_lock = xSemaphoreCreateMutex();
}

void AnchorWeb_SetInfo(const AnchorWebInfo &info) {
  Lock l;
  g_info = info;
}

void AnchorWeb_SetTrack(int n, bool (*get)(int, float *, float *)) {
  if (n > kTrackMax) n = kTrackMax;
  Lock l;
  int k = 0;
  for (int age = n - 1; age >= 0; age--) {
    if (get(age, &g_track[k][0], &g_track[k][1])) k++;
  }
  g_track_n = k;
}

void AnchorWeb_Register(void *server) {
  const httpd_uri_t page = {.uri = "/mouillage", .method = HTTP_GET, .handler = onPage, .user_ctx = nullptr};
  const httpd_uri_t json = {.uri = "/mouillage.json", .method = HTTP_GET, .handler = onJson, .user_ctx = nullptr};
  httpd_register_uri_handler(server, &page);
  httpd_register_uri_handler(server, &json);
}
