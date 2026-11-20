#include <stdio.h>
#include <string.h>
#include "prov_forms.h"
#include "prov_internal.h"

#define ESC_CAP 200

static const char PAGE_HEAD[] =
    "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"UTF-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>RecyScale setup</title><style>"
    "*{box-sizing:border-box}body{margin:0;font-family:system-ui,sans-serif;background:#f2f4f3;color:#17211c}"
    ".card{max-width:460px;margin:12px auto;background:#fff;border-radius:12px;box-shadow:0 1px 4px #0002;overflow:hidden}"
    "h1{margin:0;padding:14px 16px;background:#1f7a4d;color:#fff;font-size:18px}"
    ".tabs{display:flex;border-bottom:1px solid #d8dedb}"
    ".tabs button{flex:1;padding:12px;border:0;background:#fff;font-size:15px;color:#4a5a52;border-bottom:3px solid transparent}"
    ".tabs button.on{color:#1f7a4d;border-bottom-color:#1f7a4d;font-weight:600}"
    ".pane{display:none;padding:14px 16px}.pane.on{display:block}"
    ".info{font-size:13px;background:#eef3f0;border-radius:8px;padding:8px 10px;margin-bottom:10px;line-height:1.5}"
    ".info b{display:inline-block;min-width:78px}"
    ".list{max-height:220px;overflow-y:auto;border:1px solid #d8dedb;border-radius:8px;margin:6px 0 10px}"
    ".net{display:flex;align-items:center;gap:8px;padding:10px;border-bottom:1px solid #eceff0;cursor:pointer}"
    ".net:last-child{border-bottom:0}.net.sel{background:#e2f3ea}.net span.n{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}"
    "label{display:block;font-size:13px;margin:10px 0 4px;color:#4a5a52}"
    "input[type=text],input[type=password]{width:100%;padding:10px;border:1px solid #b9c4be;border-radius:8px;font-size:16px}"
    ".row{display:flex;align-items:center;gap:6px;margin-top:6px;font-size:13px}"
    ".btn{display:block;width:100%;padding:12px;margin-top:14px;border:0;border-radius:8px;background:#1f7a4d;color:#fff;font-size:16px}"
    ".lnk{font-size:14px;color:#1f7a4d;text-decoration:none}"
    ".hint{font-size:12px;color:#6b7a72;margin-top:4px}"
    ".big{font-size:44px;font-weight:700;text-align:center;margin:6px 0 2px;font-variant-numeric:tabular-nums}"
    ".sub{font-size:13px;text-align:center;color:#4a5a52;min-height:18px}"
    ".bar{height:10px;background:#e3e8e5;border-radius:6px;margin:10px 0;overflow:hidden}"
    ".bar>div{height:100%;width:0;background:#1f7a4d;transition:width .3s}"
    ".msg{font-size:14px;min-height:20px;padding:8px 10px;border-radius:8px;background:#eef3f0;margin:8px 0}"
    ".msg.fail{background:#fde8e6;color:#8a1f12}.msg.done{background:#e2f3ea;color:#14522f}.msg.ask{background:#fff3d6;color:#6b4a00}"
    ".banner{font-size:13px;background:#fff3d6;color:#6b4a00;border-radius:8px;padding:8px 10px;margin:8px 0}"
    ".grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}.grid .btn{margin-top:8px;padding:12px 6px;font-size:15px}"
    ".btn.alt{background:#4a5a52}.btn.warn{background:#b3261e}.btn:disabled{opacity:.45}"
    "input[type=text].num{font-size:20px;text-align:center}"
    "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:8px}th,td{padding:6px 4px;text-align:right;border-bottom:1px solid #eceff0}"
    "th:first-child,td:first-child{text-align:left}"
    "</style></head><body><div class=\"card\"><h1>RecyScale setup</h1>"
    "<div class=\"tabs\"><button id=\"t1\" class=\"on\" type=\"button\">Wi-Fi</button>"
    "<button id=\"t2\" type=\"button\">Calibration</button></div>"
    "<div id=\"p1\" class=\"pane on\"><div class=\"info\" id=\"info\"></div>"
    "<div class=\"info\" id=\"slots\"></div>"
    "<div style=\"display:flex;justify-content:space-between;align-items:center\"><b>Networks</b>"
    "<a class=\"lnk\" href=\"/scan\">Rescan</a></div><div class=\"list\" id=\"list\"></div>"
    "<form id=\"wf\" method=\"POST\" action=\"/wifi\" autocomplete=\"off\">"
    "<label for=\"ssid\">Network name (SSID)</label>"
    "<input type=\"text\" id=\"ssid\" name=\"ssid\" maxlength=\"32\" required>"
    "<label for=\"pw\">Password (leave empty for an open network)</label>"
    "<input type=\"password\" id=\"pw\" name=\"password\" maxlength=\"64\" autocomplete=\"new-password\">"
    "<div class=\"row\"><input type=\"checkbox\" id=\"show\"><label for=\"show\" style=\"margin:0\">Show password</label></div>"
    "<label for=\"dk\">Device key (optional, write-only)</label>"
    "<input type=\"password\" id=\"dk\" name=\"device_key\" maxlength=\"128\" autocomplete=\"new-password\">"
    "<div class=\"hint\">Saved as Wi-Fi slot 2. Slot 1 is never changed. The device key is never shown again.</div>"
    "<button class=\"btn\" type=\"submit\">Save</button></form>"
    "<div class=\"msg\" id=\"wm\" style=\"display:none\"></div></div>"
    "<div id=\"p2\" class=\"pane\">"
    "<div class=\"big\" id=\"wv\">--</div><div class=\"sub\" id=\"ws\"></div>"
    "<div class=\"bar\"><div id=\"pb\"></div></div><div class=\"msg\" id=\"cm\"></div>"
    "<div id=\"imp\" class=\"banner\" style=\"display:none\">Imported - verify with a known weight</div>"
    "<div id=\"dfl\" class=\"banner\" style=\"display:none\">Default calibration - verify with a known weight</div>"
    "<label for=\"kg\">Known weight (kg)</label>"
    "<input type=\"text\" class=\"num\" id=\"kg\" inputmode=\"decimal\" autocomplete=\"off\" placeholder=\"1.000\">"
    "<div class=\"hint\" id=\"sg\"></div>"
    "<button class=\"btn\" id=\"bcal\" type=\"button\">Calibrate</button>"
    "<button class=\"btn warn\" id=\"bok\" type=\"button\" style=\"display:none\">Confirm and save</button>"
    "<div class=\"grid\"><button class=\"btn alt\" id=\"btare\" type=\"button\">Tare</button>"
    "<button class=\"btn alt\" id=\"bver\" type=\"button\">Verify</button>"
    "<button class=\"btn alt\" id=\"bres\" type=\"button\">Restore previous</button>"
    "<button class=\"btn warn\" id=\"brst\" type=\"button\">Reset</button></div>"
    "<div class=\"hint\">Put the weight on the scale first, then type its weight and press Calibrate. "
    "This page is open to anyone who joins this network.</div>"
    "<b style=\"display:block;margin-top:14px\">Calibration</b><div class=\"hint\" id=\"cs\"></div>"
    "<table id=\"ct\"></table></div></div>";

static const char PAGE_DATA_OPEN[] = "<script>var D={";

static const char PAGE_TAIL[] =
    "};function $(i){return document.getElementById(i)}"
    "function tx(t,s){var e=document.createElement(t);e.textContent=s;return e}"
    "function tab(n){$('t1').className=n==1?'on':'';$('t2').className=n==2?'on':'';"
    "$('p1').className='pane'+(n==1?' on':'');$('p2').className='pane'+(n==2?' on':'')}"
    "$('t1').onclick=function(){tab(1)};$('t2').onclick=function(){tab(2)};"
    "function row(k,v){var d=document.createElement('div');var b=tx('b',k);d.appendChild(b);d.appendChild(document.createTextNode(v));return d}"
    "var inf=$('info');inf.appendChild(row('Device',D.id));inf.appendChild(row('MAC',D.mac));inf.appendChild(row('Portal',D.ap));"
    "var sl=$('slots');sl.appendChild(row('Slot 1',D.s1||'(empty)'));sl.appendChild(row('Slot 2',D.s2||'(empty)'));"
    "var NS='http://www.w3.org/2000/svg';"
    "function bars(r){var n=r>-55?4:r>-65?3:r>-75?2:1;var s=document.createElementNS(NS,'svg');"
    "s.setAttribute('width','20');s.setAttribute('height','16');s.setAttribute('viewBox','0 0 20 16');"
    "for(var i=0;i<4;i++){var q=document.createElementNS(NS,'rect');q.setAttribute('x',i*5);q.setAttribute('width','3');"
    "q.setAttribute('y',14-i*4);q.setAttribute('height',2+i*4);q.setAttribute('fill',i<n?(n>2?'#1f7a4d':'#d98a00'):'#cfd6d2');s.appendChild(q)}return s}"
    "function lock(){var s=document.createElementNS(NS,'svg');s.setAttribute('width','14');s.setAttribute('height','16');"
    "s.setAttribute('viewBox','0 0 14 16');var p=document.createElementNS(NS,'path');"
    "p.setAttribute('d','M3 7V5a4 4 0 0 1 8 0v2h1v8H2V7zm2 0h4V5a2 2 0 0 0-4 0z');p.setAttribute('fill','#6b7a72');s.appendChild(p);return s}"
    "var L=$('list');D.n.sort(function(a,b){return b[1]-a[1]});"
    "if(!D.n.length){var e=tx('div','No networks found. Tap Rescan.');e.style.padding='10px';L.appendChild(e)}"
    "D.n.forEach(function(n){var r=document.createElement('div');r.className='net';r.appendChild(tx('span',n[0]));"
    "r.firstChild.className='n';if(!n[2])r.appendChild(lock());r.appendChild(bars(n[1]));"
    "r.onclick=function(){$('ssid').value=n[0];var l=L.children;for(var i=0;i<l.length;i++)l[i].className='net';r.className='net sel';$('pw').focus()};"
    "L.appendChild(r)});"
    "$('show').onchange=function(){$('pw').type=this.checked?'text':'password'};";

static const char PAGE_CAL_JS[] =
    "function api(m,u,b,cb){var x=new XMLHttpRequest();x.open(m,u);x.timeout=8000;"
    "if(m=='POST'){x.setRequestHeader('X-Recy','1');x.setRequestHeader('Content-Type','application/x-www-form-urlencoded')}"
    "x.onload=function(){var j=null;try{j=JSON.parse(x.responseText)}catch(e){}cb(x.status,j,x.responseText)};"
    "x.onerror=x.ontimeout=function(){cb(0,null,'')};x.send(b)}"
    "$('wf').onsubmit=function(ev){ev.preventDefault();var m=$('wm');m.style.display='block';m.textContent='Saving...';"
    "var b='ssid='+encodeURIComponent($('ssid').value)+'&password='+encodeURIComponent($('pw').value)+'&device_key='+encodeURIComponent($('dk').value);"
    "api('POST','/wifi',b,function(s,j,t){if(s==200)m.textContent='Saved, restarting. The scale will join the saved network. You can close this page.';"
    "else if(s==409)m.textContent='A calibration job is running, try again when it has finished';"
    "else m.textContent='Could not save ('+s+'): '+(t||'no connection').slice(0,120)})};"
    "function num(v,d){return typeof v==='number'?v.toFixed(d):'--'}"
    "function kgv(){return encodeURIComponent($('kg').value.trim())}"
    "var RUN={settling:1,measuring:1,busy:1,remove:1,place:1},last='idle',pend=null,dis=false;"
    "function setMsg(t,c){var m=$('cm');m.textContent=t;m.className='msg'+(c?' '+c:'')}"
    "function lockUi(on){['bcal','btare','bver','bres','brst','bok'].forEach(function(i){$(i).disabled=on})}"
    "function pollW(){api('GET','/api/weight',null,function(s,j){"
    "if(s==200&&j){var st=j.state,run=!!RUN[st];"
    "var v=j.kg!==null?j.kg:(run?j.live:null);$('wv').textContent=v!==null?num(v,3)+' kg':'--';"
    "$('ws').textContent='Status: '+j.status+(j.stable?' (stable)':'')+' | noise '+num(j.noise_g,2)+' g';"
    "$('pb').style.width=Math.round(j.progress*100)+'%';"
    "var c=st=='fail'?'fail':st=='done'?'done':st=='needs_confirm'?'ask':'';"
    "if(st!='idle')setMsg((run?st+': ':'')+j.msg,c);"
    "lockUi(run);pend=(st=='needs_confirm'&&j.pending_kg!==null)?j.pending_kg:null;if(st!='needs_confirm')dis=false;"
    "var bo=$('bok');bo.style.display=(pend!==null&&!dis)?'block':'none';if(pend!==null)bo.textContent='Confirm '+pend.toFixed(3)+' kg and save';"
    "if(st!=last){last=st;if(st=='done'||st=='fail'||st=='needs_confirm')loadCal()}}"
    "else{$('wv').textContent='--';$('pb').style.width='0%';pend=null;$('bok').style.display='none';"
    "$('ws').textContent=s===0?'No connection to the scale':'Scale not answering (status '+s+')'}"
    "setTimeout(pollW,500)})}"
    "function loadCal(){api('GET','/api/cal',null,function(s,j){if(s!=200||!j)return;"
    "$('imp').style.display=j.imported_unverified?'block':'none';$('dfl').style.display=j.source=='default'?'block':'none';"
    "var t=$('ct');while(t.firstChild)t.removeChild(t.firstChild);"
    "var h=document.createElement('tr');['kg','tests','+/- g','counts/kg','resid g'].forEach(function(x){h.appendChild(tx('th',x))});t.appendChild(h);"
    "j.points.forEach(function(p){var r=document.createElement('tr');"
    "[num(p.kg,3),String(p.tests),num(p.u_g,2),num(p.cpk,0),p.resid_g===null?'--':num(p.resid_g,2)].forEach(function(x){r.appendChild(tx('td',x))});t.appendChild(r)});"
    "var q=j.npoints+' of '+j.max_points+' points, model '+j.model+', quality '+j.grade+', noise '+num(j.noise_g,2)+' g, resolution '+num(j.g_per_count,4)+' g/count';"
    "if(j.full)q+='. Table full';$('cs').textContent=q;"
    "$('sg').textContent=j.suggest_kg!==null?'Suggested next weight: '+num(j.suggest_kg,3)+' kg':''})}"
    "function post(u,b){setMsg('Starting...','');api('POST',u,b,function(s,j){"
    "if(s==202){last='idle';return}"
    "if(s==409)setMsg('Another job is running, wait for it to finish','fail');"
    "else if(j&&j.error)setMsg(j.error,'fail');else setMsg('Request failed ('+s+')','fail')})}"
    "$('bcal').onclick=function(){post('/api/calibrate','kg='+kgv()+'&confirm=0')};"
    "$('bok').onclick=function(){if(pend===null||dis)return;var k=pend;pend=null;dis=true;$('bok').style.display='none';post('/api/calibrate','kg='+encodeURIComponent(String(k))+'&confirm=1')};"
    "$('kg').oninput=function(){dis=true;$('bok').style.display='none'};"
    "$('btare').onclick=function(){if(confirm('Remove everything from the scale, then tare?'))post('/api/tare','')};"
    "$('bver').onclick=function(){if(confirm('Verify asks you to remove and replace the weight 3 times. Start?'))post('/api/verify','kg='+kgv())};"
    "$('bres').onclick=function(){if(confirm('Restore the previous calibration?'))post('/api/restore','')};"
    "$('brst').onclick=function(){if(confirm('Reset erases the calibration table. Continue?'))post('/api/reset','confirm=1')};"
    "loadCal();pollW();";

static const char PAGE_END[] = "</script></div></body></html>";

static esp_err_t chunk(httpd_req_t *req, const char *s)
{
    return httpd_resp_send_chunk(req, s, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t send_kv(httpd_req_t *req, const char *key, const char *value, bool last)
{
    char esc[ESC_CAP];
    char line[ESC_CAP + 24];
    prov_json_escape(value ? value : "", esc, sizeof(esc));
    snprintf(line, sizeof(line), "\"%s\":\"%s\"%s", key, esc, last ? "" : ",");
    return chunk(req, line);
}

esp_err_t prov_page_send(httpd_req_t *req, const prov_page_data_t *d)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t e = chunk(req, PAGE_HEAD);
    if (e == ESP_OK) {
        e = chunk(req, PAGE_DATA_OPEN);
    }
    if (e == ESP_OK) {
        e = send_kv(req, "ap", d->ap_ssid, false);
    }
    if (e == ESP_OK) {
        e = send_kv(req, "id", d->device_id, false);
    }
    if (e == ESP_OK) {
        e = send_kv(req, "mac", d->mac, false);
    }
    if (e == ESP_OK) {
        e = send_kv(req, "s1", d->slot1, false);
    }
    if (e == ESP_OK) {
        e = send_kv(req, "s2", d->slot2, false);
    }
    if (e == ESP_OK) {
        e = chunk(req, "\"n\":[");
    }
    for (size_t i = 0; e == ESP_OK && i < d->n_aps; i++) {
        char esc[ESC_CAP];
        char line[ESC_CAP + 24];
        prov_json_escape(d->aps[i].ssid, esc, sizeof(esc));
        snprintf(line, sizeof(line), "%s[\"%s\",%d,%d]", i ? "," : "", esc, (int)d->aps[i].rssi, d->aps[i].open ? 1 : 0);
        e = chunk(req, line);
    }
    if (e == ESP_OK) {
        e = chunk(req, "]");
    }
    if (e == ESP_OK) {
        e = chunk(req, PAGE_TAIL);
    }
    if (e == ESP_OK) {
        e = chunk(req, PAGE_CAL_JS);
    }
    if (e == ESP_OK) {
        e = chunk(req, PAGE_END);
    }
    if (e != ESP_OK) {
        httpd_resp_send_chunk(req, NULL, 0);
        return e;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

esp_err_t prov_page_send_saved(httpd_req_t *req)
{
    static const char SAVED[] =
        "<!DOCTYPE html><html><head><meta charset=\"UTF-8\">"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Saved</title></head>"
        "<body style=\"font-family:system-ui,sans-serif;text-align:center;padding:40px 16px\">"
        "<h2>Saved, restarting</h2><p>The scale is restarting and will join the saved network. "
        "You can close this page.</p></body></html>";
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, SAVED, HTTPD_RESP_USE_STRLEN);
}
