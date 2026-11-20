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
    "</style></head><body><div class=\"card\"><h1>RecyScale setup</h1>"
    "<div class=\"tabs\"><button id=\"t1\" class=\"on\" type=\"button\">Wi-Fi</button>"
    "<button id=\"t2\" type=\"button\">Calibration</button></div>"
    "<div id=\"p1\" class=\"pane on\"><div class=\"info\" id=\"info\"></div>"
    "<div class=\"info\" id=\"slots\"></div>"
    "<div style=\"display:flex;justify-content:space-between;align-items:center\"><b>Networks</b>"
    "<a class=\"lnk\" href=\"/scan\">Rescan</a></div><div class=\"list\" id=\"list\"></div>"
    "<form method=\"POST\" action=\"/wifi\" autocomplete=\"off\">"
    "<label for=\"ssid\">Network name (SSID)</label>"
    "<input type=\"text\" id=\"ssid\" name=\"ssid\" maxlength=\"32\" required>"
    "<label for=\"pw\">Password (leave empty for an open network)</label>"
    "<input type=\"password\" id=\"pw\" name=\"password\" maxlength=\"64\" autocomplete=\"new-password\">"
    "<div class=\"row\"><input type=\"checkbox\" id=\"show\"><label for=\"show\" style=\"margin:0\">Show password</label></div>"
    "<label for=\"dk\">Device key (optional, write-only)</label>"
    "<input type=\"password\" id=\"dk\" name=\"device_key\" maxlength=\"128\" autocomplete=\"new-password\">"
    "<div class=\"hint\">Saved as Wi-Fi slot 2. Slot 1 is never changed. The device key is never shown again.</div>"
    "<button class=\"btn\" type=\"submit\">Save</button></form></div>"
    "<div id=\"p2\" class=\"pane\"><p>Calibration - coming next</p></div></div>";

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
    "$('show').onchange=function(){$('pw').type=this.checked?'text':'password'};"
    "</script></div></body></html>";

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
