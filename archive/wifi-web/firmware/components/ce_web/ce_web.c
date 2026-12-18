/* ce_web.c - WiFi AP/STA, embedded web calculator, WebSocket mirror,
 * script/AppVar file API and firmware OTA for the ESP32-S3 calculator.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_http_server.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "ce_port.h"
#include "ce_ui.h"
#include "ce_web.h"

extern const uint8_t web_index_html_gz[];
extern const size_t web_index_html_gz_len;

static const char *TAG = "ce_web";
#define CE_FW_VERSION "0.2.0"

typedef struct {
	uint8_t mode; /* 0 = SoftAP, 1 = STA */
	char ap_ssid[33];
	char ap_pass[65];
	char sta_ssid[33];
	char sta_pass[65];
} web_cfg_t;

static web_cfg_t s_cfg = {
	.mode = 0,
	.ap_ssid = "Calc-AP",
	.ap_pass = "",
	.sta_ssid = "",
	.sta_pass = "",
};

static struct {
	bool ap_active;
	bool sta_mode;
	bool connected;
	char ssid[33];
	char ip[16];
	int rssi;
	int clients;
} s_net;

static SemaphoreHandle_t s_cfg_lock;
static SemaphoreHandle_t s_net_lock;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static httpd_handle_t s_httpd;
static httpd_handle_t s_ws_httpd;
static bool s_wifi_started;
static bool s_started;

/* WebSocket mirror state. */
static SemaphoreHandle_t s_ws_send_lock;
static SemaphoreHandle_t s_pending_lock;
static volatile int s_ws_fd = -1;
static volatile bool s_ws_full = true;
static uint8_t *s_pending; /* 320x240 index framebuffer, latest dirty bands */
static uint8_t *s_send;    /* snapshot copied for transmission */
static uint8_t *s_txbuf;   /* one WS binary frame */
static uint16_t s_dirty_mask;
static TaskHandle_t s_push_task;

/* ------------------------------------------------------------------------- */
/* Configuration                                                             */
/* ------------------------------------------------------------------------- */

static void cfg_copy(web_cfg_t *out)
{
	xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
	*out = s_cfg;
	xSemaphoreGive(s_cfg_lock);
}

static void save_cfg(void)
{
	nvs_handle_t h;
	if (nvs_open("ce_web", NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_u8(h, "mode", s_cfg.mode);
	nvs_set_str(h, "ap_ssid", s_cfg.ap_ssid);
	nvs_set_str(h, "ap_pass", s_cfg.ap_pass);
	nvs_set_str(h, "sta_ssid", s_cfg.sta_ssid);
	nvs_set_str(h, "sta_pass", s_cfg.sta_pass);
	nvs_commit(h);
	nvs_close(h);
}

static void load_cfg(void)
{
	nvs_handle_t h;
	uint8_t u8;
	size_t len;

	if (nvs_open("ce_web", NVS_READONLY, &h) != ESP_OK)
		return;
	if (nvs_get_u8(h, "mode", &u8) == ESP_OK)
		s_cfg.mode = u8 ? 1 : 0;
	len = sizeof s_cfg.ap_ssid;
	if (nvs_get_str(h, "ap_ssid", s_cfg.ap_ssid, &len) != ESP_OK)
		snprintf(s_cfg.ap_ssid, sizeof s_cfg.ap_ssid, "Calc-AP");
	len = sizeof s_cfg.ap_pass;
	if (nvs_get_str(h, "ap_pass", s_cfg.ap_pass, &len) != ESP_OK)
		s_cfg.ap_pass[0] = 0;
	len = sizeof s_cfg.sta_ssid;
	if (nvs_get_str(h, "sta_ssid", s_cfg.sta_ssid, &len) != ESP_OK)
		s_cfg.sta_ssid[0] = 0;
	len = sizeof s_cfg.sta_pass;
	if (nvs_get_str(h, "sta_pass", s_cfg.sta_pass, &len) != ESP_OK)
		s_cfg.sta_pass[0] = 0;
	nvs_close(h);
	/* Upgrade from the old firmware default: open hotspot, no password. */
	if (strcmp(s_cfg.ap_pass, "khicas1234") == 0) {
		s_cfg.ap_pass[0] = 0;
		save_cfg();
		ESP_LOGI(TAG, "cleared old default AP password (open hotspot)");
	}
}

/* ------------------------------------------------------------------------- */
/* WiFi                                                                      */
/* ------------------------------------------------------------------------- */

static void net_update(void)
{
	uint8_t mac[6] = {0};
	esp_netif_ip_info_t ipinfo;
	esp_netif_t *nf = s_net.sta_mode ? s_sta_netif : s_ap_netif;

	if (nf != NULL && esp_netif_get_ip_info(nf, &ipinfo) == ESP_OK && ipinfo.ip.addr != 0) {
		char ip[16];
		snprintf(ip, sizeof ip, IPSTR, IP2STR(&ipinfo.ip));
		xSemaphoreTake(s_net_lock, portMAX_DELAY);
		snprintf(s_net.ip, sizeof s_net.ip, "%s", ip);
		xSemaphoreGive(s_net_lock);
	}
	wifi_ap_record_t ap;
	if (s_net.sta_mode && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
		xSemaphoreTake(s_net_lock, portMAX_DELAY);
		s_net.rssi = ap.rssi;
		xSemaphoreGive(s_net_lock);
	}
	(void) mac;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void) arg;
	if (base == WIFI_EVENT) {
		switch (id) {
		case WIFI_EVENT_AP_START:
			xSemaphoreTake(s_net_lock, portMAX_DELAY);
			s_net.ap_active = true;
			s_net.sta_mode = false;
			xSemaphoreGive(s_net_lock);
			net_update();
			ESP_LOGI(TAG, "SoftAP started: %s", s_cfg.ap_ssid);
			break;
		case WIFI_EVENT_AP_STOP:
			xSemaphoreTake(s_net_lock, portMAX_DELAY);
			s_net.ap_active = false;
			s_net.clients = 0;
			xSemaphoreGive(s_net_lock);
			break;
		case WIFI_EVENT_AP_STACONNECTED:
			xSemaphoreTake(s_net_lock, portMAX_DELAY);
			if (s_net.clients < 32) s_net.clients++;
			xSemaphoreGive(s_net_lock);
			break;
		case WIFI_EVENT_AP_STADISCONNECTED:
			xSemaphoreTake(s_net_lock, portMAX_DELAY);
			if (s_net.clients > 0) s_net.clients--;
			xSemaphoreGive(s_net_lock);
			break;
		case WIFI_EVENT_STA_START:
			if (s_cfg.mode == 1)
				esp_wifi_connect();
			break;
		case WIFI_EVENT_STA_DISCONNECTED:
			xSemaphoreTake(s_net_lock, portMAX_DELAY);
			s_net.connected = false;
			s_net.ip[0] = 0;
			s_net.rssi = 0;
			xSemaphoreGive(s_net_lock);
			if (s_cfg.mode == 1) {
				ESP_LOGW(TAG, "STA disconnected; retrying");
				esp_wifi_connect();
			}
			break;
		default:
			break;
		}
	} else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		ip_event_got_ip_t *ev = (ip_event_got_ip_t *) data;
		xSemaphoreTake(s_net_lock, portMAX_DELAY);
		s_net.connected = true;
		snprintf(s_net.ip, sizeof s_net.ip, IPSTR, IP2STR(&ev->ip_info.ip));
		snprintf(s_net.ssid, sizeof s_net.ssid, "%s", s_cfg.sta_ssid);
		xSemaphoreGive(s_net_lock);
		net_update();
		ESP_LOGI(TAG, "STA got IP " IPSTR, IP2STR(&ev->ip_info.ip));
		ce_time_start_sntp();
	}
}

static void wifi_apply_config(void)
{
	web_cfg_t cfg;
	cfg_copy(&cfg);
	wifi_config_t wc;

	if (s_wifi_started) {
		esp_wifi_stop();
		s_wifi_started = false;
	}
	memset(&wc, 0, sizeof wc);
	xSemaphoreTake(s_net_lock, portMAX_DELAY);
	s_net.ap_active = false;
	s_net.connected = false;
	s_net.clients = 0;
	s_net.sta_mode = cfg.mode == 1;
	s_net.ip[0] = 0;
	s_net.ssid[0] = 0;
	s_net.rssi = 0;
	xSemaphoreGive(s_net_lock);

	if (cfg.mode == 0) {
		bool open = strlen(cfg.ap_pass) < 8;
		snprintf((char *) wc.ap.ssid, sizeof wc.ap.ssid, "%.31s", cfg.ap_ssid);
		wc.ap.ssid_len = (uint8_t) strlen(cfg.ap_ssid);
		snprintf((char *) wc.ap.password, sizeof wc.ap.password, "%.63s", cfg.ap_pass);
		wc.ap.channel = 1;
		wc.ap.max_connection = 4;
		wc.ap.authmode = open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
		wc.ap.pmf_cfg.capable = true;
		wc.ap.pmf_cfg.required = false;
		esp_wifi_set_mode(WIFI_MODE_AP);
		esp_wifi_set_config(WIFI_IF_AP, &wc);
		esp_wifi_start();
		s_wifi_started = true;
		vTaskDelay(pdMS_TO_TICKS(120));
		net_update();
		ESP_LOGI(TAG, "AP %s started (%s), IP %s", cfg.ap_ssid, open ? "OPEN" : "WPA2", s_net.ip);
	} else {
		snprintf((char *) wc.sta.ssid, sizeof wc.sta.ssid, "%.31s", cfg.sta_ssid);
		snprintf((char *) wc.sta.password, sizeof wc.sta.password, "%.63s", cfg.sta_pass);
		wc.sta.threshold.authmode = strlen(cfg.sta_pass) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
		wc.sta.pmf_cfg.capable = true;
		wc.sta.pmf_cfg.required = false;
		esp_wifi_set_mode(WIFI_MODE_STA);
		esp_wifi_set_config(WIFI_IF_STA, &wc);
		esp_wifi_start();
		s_wifi_started = true;
		ESP_LOGI(TAG, "STA connecting to %s", cfg.sta_ssid);
	}
}

static void apply_task(void *arg)
{
	(void) arg;
	vTaskDelay(pdMS_TO_TICKS(350));
	wifi_apply_config();
	vTaskDelete(NULL);
}

static void schedule_apply(void)
{
	xTaskCreate(apply_task, "wifi_apply", 4096, NULL, 4, NULL);
}

void ce_web_toggle_mode(void)
{
	web_cfg_t cfg;
	cfg_copy(&cfg);
	if (cfg.mode == 0 && cfg.sta_ssid[0] == 0) {
		ESP_LOGW(TAG, "no STA SSID configured; staying in SoftAP");
		return;
	}
	xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
	s_cfg.mode = s_cfg.mode ? 0 : 1;
	save_cfg();
	xSemaphoreGive(s_cfg_lock);
	wifi_apply_config();
}

static void ui_net_status(ce_net_status_t *out)
{
	web_cfg_t cfg;
	cfg_copy(&cfg);
	xSemaphoreTake(s_net_lock, portMAX_DELAY);
	out->sta_mode = cfg.mode == 1;
	out->connected = s_net.connected;
	out->ap_active = s_net.ap_active;
	snprintf(out->ssid, sizeof out->ssid, "%s", s_net.ssid[0] ? s_net.ssid : cfg.sta_ssid);
	snprintf(out->ip, sizeof out->ip, "%s", s_net.ip);
	snprintf(out->ap_ssid, sizeof out->ap_ssid, "%s", cfg.ap_ssid);
	snprintf(out->ap_pass, sizeof out->ap_pass, "%s", cfg.ap_pass);
	out->rssi = s_net.rssi;
	out->clients = s_net.clients;
	xSemaphoreGive(s_net_lock);
	if (out->ip[0] == 0 && cfg.mode == 0)
		snprintf(out->ip, sizeof out->ip, "192.168.4.1");
}

/* ------------------------------------------------------------------------- */
/* Small JSON helpers (avoid an external cJSON dependency)                   */
/* ------------------------------------------------------------------------- */

static void json_escape(const char *in, char *out, size_t cap)
{
	size_t o = 0;
	if (cap == 0)
		return;
	if (in == NULL) in = "";
	for (const unsigned char *p = (const unsigned char *) in; *p && o + 2 < cap; p++) {
		if (*p == '"' || *p == '\\') {
			if (o + 3 >= cap) break;
			out[o++] = '\\';
			out[o++] = (char) *p;
		} else if (*p == '\n') {
			if (o + 2 >= cap) break;
			out[o++] = '\\'; out[o++] = 'n';
		} else if (*p == '\r') {
			if (o + 2 >= cap) break;
			out[o++] = '\\'; out[o++] = 'r';
		} else if (*p == '\t') {
			if (o + 2 >= cap) break;
			out[o++] = '\\'; out[o++] = 't';
		} else if (*p >= 32) {
			out[o++] = (char) *p;
		}
	}
	out[o] = 0;
}

static const char *json_value(const char *body, const char *key)
{
	char pat[48];
	const char *p;
	snprintf(pat, sizeof pat, "\"%s\"", key);
	p = strstr(body, pat);
	if (p == NULL)
		return NULL;
	p += strlen(pat);
	while (*p && isspace((unsigned char) *p)) p++;
	if (*p != ':')
		return NULL;
	p++;
	while (*p && isspace((unsigned char) *p)) p++;
	return p;
}

static bool json_string(const char *body, const char *key, char *out, size_t cap)
{
	const char *p = json_value(body, key);
	size_t o = 0;

	if (p == NULL || *p != '"' || cap == 0)
		return false;
	p++;
	while (*p && *p != '"') {
		char ch = *p++;
		if (ch == '\\' && *p) {
			char e = *p++;
			switch (e) {
			case 'n': ch = '\n'; break;
			case 'r': ch = '\r'; break;
			case 't': ch = '\t'; break;
			default: ch = e; break;
			}
		}
		if (o + 1 < cap)
			out[o++] = ch;
	}
	out[o] = 0;
	return *p == '"';
}

static bool json_int64(const char *body, const char *key, int64_t *out)
{
	const char *p = json_value(body, key);
	char *end = NULL;
	if (p == NULL)
		return false;
	long long v = strtoll(p, &end, 10);
	if (end == p)
		return false;
	*out = (int64_t) v;
	return true;
}

static bool json_bool(const char *body, const char *key, bool *out)
{
	const char *p = json_value(body, key);
	if (p == NULL)
		return false;
	if (strncmp(p, "true", 4) == 0) { *out = true; return true; }
	if (strncmp(p, "false", 5) == 0) { *out = false; return true; }
	return false;
}

static char *read_body(httpd_req_t *req, size_t max_len)
{
	if (req->content_len == 0 || req->content_len > max_len)
		return NULL;
	char *buf = malloc(req->content_len + 1);
	if (buf == NULL)
		return NULL;
	size_t got = 0;
	while (got < req->content_len) {
		int r = httpd_req_recv(req, buf + got, req->content_len - got);
		if (r <= 0) {
			if (r == HTTPD_SOCK_ERR_TIMEOUT)
				continue;
			free(buf);
			return NULL;
		}
		got += (size_t) r;
	}
	buf[got] = 0;
	return buf;
}

/* ------------------------------------------------------------------------- */
/* HTTP helpers                                                              */
/* ------------------------------------------------------------------------- */

static esp_err_t send_json_str(httpd_req_t *req, const char *status, const char *json)
{
	httpd_resp_set_status(req, status);
	httpd_resp_set_type(req, "application/json");
	httpd_resp_set_hdr(req, "Cache-Control", "no-store");
	return httpd_resp_sendstr(req, json);
}

static esp_err_t send_err(httpd_req_t *req, const char *status, const char *msg)
{
	char out[256], esc[160];
	json_escape(msg, esc, sizeof esc);
	snprintf(out, sizeof out, "{\"ok\":false,\"error\":\"%s\"}", esc);
	return send_json_str(req, status, out);
}

static bool query_param(const char *uri, const char *key, char *out, size_t cap)
{
	const char *q = strchr(uri, '?');
	char kbuf[32];
	size_t klen = strlen(key);

	if (q == NULL || cap == 0)
		return false;
	q++;
	while (*q) {
		const char *amp = strchr(q, '&');
		const char *eq = strchr(q, '=');
		size_t seglen = amp ? (size_t) (amp - q) : strlen(q);
		if (eq == NULL || eq > q + seglen)
			eq = q + seglen;
		size_t keylen = (size_t) (eq - q);
		if (keylen == klen && strncmp(q, key, klen) == 0) {
			const char *v = (eq < q + seglen) ? eq + 1 : q + seglen;
			size_t vlen = seglen - (size_t) (v - q);
			size_t o = 0;
			for (size_t i = 0; i < vlen && o + 1 < cap; i++) {
				char ch = v[i];
				if (ch == '+') {
					ch = ' ';
				} else if (ch == '%' && i + 2 < vlen) {
					char hex[3] = {v[i + 1], v[i + 2], 0};
					ch = (char) strtol(hex, NULL, 16);
					i += 2;
				}
				out[o++] = ch;
			}
			out[o] = 0;
			return true;
		}
		if (amp == NULL)
			break;
		q = amp + 1;
	}
	(void) kbuf;
	return false;
}

static bool safe_filename(const char *name)
{
	size_t n = strlen(name);
	if (n == 0 || n >= 48 || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
		return false;
	for (const char *p = name; *p; p++) {
		unsigned char c = (unsigned char) *p;
		if (!(isalnum(c) || c == '.' || c == '_' || c == '-'))
			return false;
	}
	return true;
}

/* ------------------------------------------------------------------------- */
/* HTTP handlers                                                             */
/* ------------------------------------------------------------------------- */

static esp_err_t root_handler(httpd_req_t *req)
{
	httpd_resp_set_type(req, "text/html; charset=utf-8");
	httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
	httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
	return httpd_resp_send(req, (const char *) web_index_html_gz, (ssize_t) web_index_html_gz_len);
}

static esp_err_t status_handler(httpd_req_t *req)
{
	web_cfg_t cfg;
	cfg_copy(&cfg);
	ce_net_status_t net;
	ce_ui_get_net_status(&net);
	time_t now = ce_time_get_epoch();
	struct tm tm;
	localtime_r(&now, &tm);
	char tstr[16], dstr[16];
	strftime(tstr, sizeof tstr, "%H:%M", &tm);
	strftime(dstr, sizeof dstr, "%Y-%m-%d", &tm);
	uint64_t st_total = 0, st_free = 0;
	ce_fs_info(&st_total, &st_free);
	char ssid_e[128], ip_e[64];
	json_escape(net.sta_mode ? net.ssid : net.ap_ssid, ssid_e, sizeof ssid_e);
	json_escape(net.ip[0] ? net.ip : "0.0.0.0", ip_e, sizeof ip_e);
	const char *mode = net.sta_mode ? "STA" : "AP";
	char out[1024];
	snprintf(out, sizeof out,
	         "{\"fw\":\"%s\",\"mode\":\"%s\",\"ap_active\":%s,\"sta_mode\":%s,"
	         "\"connected\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
	         "\"clients\":%d,\"epoch\":%lld,\"time\":\"%s\",\"date\":\"%s\","
	         "\"time_valid\":%s,\"theme\":%d,\"theme_name\":\"%s\","
	         "\"sleep\":%d,\"overlay\":%s,"
	         "\"heap_internal\":%u,\"heap_psram\":%u,"
	         "\"storage_total\":%llu,\"storage_free\":%llu,"
	         "\"uptime_ms\":%llu}",
	         CE_FW_VERSION, mode, net.ap_active ? "true" : "false",
	         net.sta_mode ? "true" : "false", net.connected ? "true" : "false",
	         ssid_e, ip_e, net.rssi, net.clients, (long long) now, tstr, dstr,
	         ce_time_is_valid() ? "true" : "false",
	         ce_ui_theme(), ce_ui_theme_name(ce_ui_theme()),
	         ce_ui_sleep_sec(),
	         ce_ui_overlay_enabled() ? "true" : "false",
	         (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
	         (unsigned) heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
	         (unsigned long long) st_total, (unsigned long long) st_free,
	         (unsigned long long) (esp_timer_get_time() / 1000));
	(void) cfg;
	return send_json_str(req, "200 OK", out);
}

static esp_err_t time_handler(httpd_req_t *req)
{
	if (req->method == HTTP_GET) {
		char out[128];
		time_t now = ce_time_get_epoch();
		snprintf(out, sizeof out, "{\"epoch\":%lld,\"valid\":%s}",
		         (long long) now, ce_time_is_valid() ? "true" : "false");
		return send_json_str(req, "200 OK", out);
	}
	char *body = read_body(req, 512);
	if (body == NULL)
		return send_err(req, "400 Bad Request", "bad body");
	int64_t epoch = 0;
	if (!json_int64(body, "epoch", &epoch) || epoch < 1577836800LL) {
		free(body);
		return send_err(req, "400 Bad Request", "missing/invalid epoch");
	}
	free(body);
	ce_time_set_epoch((time_t) epoch);
	ESP_LOGI(TAG, "time set by browser: %lld", (long long) epoch);
	char out[128];
	snprintf(out, sizeof out, "{\"ok\":true,\"epoch\":%lld}", (long long) epoch);
	return send_json_str(req, "200 OK", out);
}

static esp_err_t settings_handler(httpd_req_t *req)
{
	if (req->method == HTTP_GET) {
		char out[256];
		snprintf(out, sizeof out,
		         "{\"theme\":%d,\"theme_name\":\"%s\","
		         "\"sleep\":%d,\"overlay\":%s}",
		         ce_ui_theme(), ce_ui_theme_name(ce_ui_theme()),
		         ce_ui_sleep_sec(),
		         ce_ui_overlay_enabled() ? "true" : "false");
		return send_json_str(req, "200 OK", out);
	}
	char *body = read_body(req, 1024);
	if (body == NULL)
		return send_err(req, "400 Bad Request", "bad body");
	int64_t v;
	bool b;
	if (json_int64(body, "theme", &v)) ce_ui_set_theme((int) v);
	if (json_int64(body, "sleep", &v)) ce_ui_set_sleep_sec((int) v);
	if (json_bool(body, "overlay", &b)) ce_ui_set_overlay_enabled(b);
	free(body);
	ce_ui_request_redraw();
	char out[256];
	snprintf(out, sizeof out,
	         "{\"ok\":true,\"theme\":%d,\"sleep\":%d,\"overlay\":%s}",
	         ce_ui_theme(), ce_ui_sleep_sec(),
	         ce_ui_overlay_enabled() ? "true" : "false");
	return send_json_str(req, "200 OK", out);
}

static esp_err_t wifi_handler(httpd_req_t *req)
{
	if (req->method == HTTP_GET) {
		web_cfg_t cfg;
		cfg_copy(&cfg);
		ce_net_status_t net;
		ce_ui_get_net_status(&net);
		char aps[128], app[192], sts[128], out[640];
		json_escape(cfg.ap_ssid, aps, sizeof aps);
		json_escape(cfg.ap_pass, app, sizeof app);
		json_escape(cfg.sta_ssid, sts, sizeof sts);
		snprintf(out, sizeof out,
		         "{\"mode\":\"%s\",\"ap_ssid\":\"%s\",\"ap_pass\":\"%s\","
		         "\"sta_ssid\":\"%s\",\"sta_pass_set\":%s,"
		         "\"ip\":\"%s\",\"connected\":%s,\"rssi\":%d}",
		         cfg.mode ? "sta" : "ap", aps, app, sts,
		         cfg.sta_pass[0] ? "true" : "false",
		         net.ip[0] ? net.ip : "", net.connected ? "true" : "false", net.rssi);
		return send_json_str(req, "200 OK", out);
	}
	char *body = read_body(req, 1536);
	if (body == NULL)
		return send_err(req, "400 Bad Request", "bad body");
	web_cfg_t cfg;
	cfg_copy(&cfg);
	char tmp[96], mode[8];
	if (json_string(body, "mode", mode, sizeof mode))
		cfg.mode = strcasecmp(mode, "sta") == 0 ? 1 : 0;
	if (json_string(body, "ap_ssid", tmp, sizeof tmp) && tmp[0])
		snprintf(cfg.ap_ssid, sizeof cfg.ap_ssid, "%.32s", tmp);
	if (json_string(body, "ap_pass", tmp, sizeof tmp)) {
		if (strlen(tmp) > 0 && strlen(tmp) < 8) {
			free(body);
			return send_err(req, "400 Bad Request", "AP password must be 8+ chars or empty");
		}
		snprintf(cfg.ap_pass, sizeof cfg.ap_pass, "%.64s", tmp);
	}
	if (json_string(body, "sta_ssid", tmp, sizeof tmp))
		snprintf(cfg.sta_ssid, sizeof cfg.sta_ssid, "%.32s", tmp);
	if (json_string(body, "sta_pass", tmp, sizeof tmp))
		snprintf(cfg.sta_pass, sizeof cfg.sta_pass, "%.64s", tmp);
	free(body);
	xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
	s_cfg = cfg;
	save_cfg();
	xSemaphoreGive(s_cfg_lock);
	schedule_apply();
	return send_json_str(req, "200 OK",
	                     "{\"ok\":true,\"applying\":true,\"message\":\"WiFi is reconfiguring\"}");
}

static esp_err_t files_handler(httpd_req_t *req)
{
	if (req->method == HTTP_GET) {
		DIR *d = opendir("/storage");
		struct dirent *e;
		char *out = malloc(8192);
		if (out == NULL)
			return send_err(req, "500 Internal Server Error", "out of memory");
		uint64_t total = 0, freeb = 0;
		ce_fs_info(&total, &freeb);
		int n = snprintf(out, 8192, "{\"files\":[");
		bool first = true;
		if (d != NULL) {
			while ((e = readdir(d)) != NULL) {
				if (e->d_name[0] == '.')
					continue;
				char path[300];
				struct stat st;
				snprintf(path, sizeof path, "/storage/%.255s", e->d_name);
				if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
					continue;
				char name_e[512];
				json_escape(e->d_name, name_e, sizeof name_e);
				int w = snprintf(out + n, 8192 - (size_t) n,
				                 "%s{\"name\":\"%s\",\"size\":%llu}",
				                 first ? "" : ",", name_e,
				                 (unsigned long long) st.st_size);
				if (w < 0 || n + w >= 8190)
					break;
				n += w;
				first = false;
			}
			closedir(d);
		}
		n += snprintf(out + n, 8192 - (size_t) n,
		              "],\"storage\":{\"total\":%llu,\"free\":%llu}}",
		              (unsigned long long) total, (unsigned long long) freeb);
		esp_err_t r = send_json_str(req, "200 OK", out);
		free(out);
		return r;
	}

	char name[64];
	if (!query_param(req->uri, "name", name, sizeof name)) {
		size_t hl = httpd_req_get_hdr_value_len(req, "X-Filename");
		if (hl > 0 && hl < sizeof name) {
			httpd_req_get_hdr_value_str(req, "X-Filename", name, sizeof name);
		} else {
			return send_err(req, "400 Bad Request", "missing name");
		}
	}
	if (!safe_filename(name))
		return send_err(req, "400 Bad Request", "invalid filename");

	char path[128];
	snprintf(path, sizeof path, "/storage/%s", name);

	if (req->method == HTTP_DELETE) {
		if (remove(path) != 0 && errno != ENOENT)
			return send_err(req, "500 Internal Server Error", "delete failed");
		char out[160], ne[96];
		json_escape(name, ne, sizeof ne);
		snprintf(out, sizeof out, "{\"ok\":true,\"deleted\":\"%s\"}", ne);
		return send_json_str(req, "200 OK", out);
	}

	if (req->method != HTTP_POST && req->method != HTTP_PUT)
		return send_err(req, "405 Method Not Allowed", "method not allowed");
	if (req->content_len == 0 || req->content_len > 4 * 1024 * 1024)
		return send_err(req, "400 Bad Request", "file empty or larger than 4 MB");
	FILE *fp = fopen(path, "wb");
	if (fp == NULL)
		return send_err(req, "500 Internal Server Error", "cannot open file");
	char buf[2048];
	size_t left = req->content_len;
	bool ok = true;
	while (left > 0) {
		size_t want = left < sizeof buf ? left : sizeof buf;
		int r = httpd_req_recv(req, buf, want);
		if (r <= 0) {
			if (r == HTTPD_SOCK_ERR_TIMEOUT)
				continue;
			ok = false;
			break;
		}
		if (fwrite(buf, 1, (size_t) r, fp) != (size_t) r) {
			ok = false;
			break;
		}
		left -= (size_t) r;
	}
	fclose(fp);
	if (!ok) {
		remove(path);
		return send_err(req, "500 Internal Server Error", "upload failed");
	}
	char out[200], ne[96];
	json_escape(name, ne, sizeof ne);
	snprintf(out, sizeof out, "{\"ok\":true,\"name\":\"%s\",\"size\":%u}",
	         ne, (unsigned) req->content_len);
	ESP_LOGI(TAG, "uploaded %s (%u bytes)", name, (unsigned) req->content_len);
	return send_json_str(req, "200 OK", out);
}

static esp_err_t file_download_handler(httpd_req_t *req)
{
	char name[64], path[128];
	if (!query_param(req->uri, "name", name, sizeof name) || !safe_filename(name))
		return send_err(req, "400 Bad Request", "invalid filename");
	snprintf(path, sizeof path, "/storage/%s", name);
	FILE *fp = fopen(path, "rb");
	if (fp == NULL)
		return send_err(req, "404 Not Found", "not found");
	httpd_resp_set_type(req, "application/octet-stream");
	char disp[128];
	snprintf(disp, sizeof disp, "attachment; filename=\"%s\"", name);
	httpd_resp_set_hdr(req, "Content-Disposition", disp);
	char buf[2048];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, fp)) > 0) {
		if (httpd_resp_send_chunk(req, buf, (ssize_t) n) != ESP_OK) {
			fclose(fp);
			httpd_resp_sendstr_chunk(req, NULL);
			return ESP_FAIL;
		}
	}
	fclose(fp);
	return httpd_resp_sendstr_chunk(req, NULL);
}

static void reboot_task(void *arg)
{
	(void) arg;
	vTaskDelay(pdMS_TO_TICKS(1200));
	esp_restart();
}

static esp_err_t ota_handler(httpd_req_t *req)
{
	if (req->method != HTTP_POST)
		return send_err(req, "405 Method Not Allowed", "POST required");
	const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
	if (part == NULL)
		return send_err(req, "500 Internal Server Error", "no OTA partition");
	if (req->content_len == 0 || req->content_len > part->size)
		return send_err(req, "400 Bad Request", "invalid firmware size");
	ESP_LOGI(TAG, "OTA starting: %u bytes -> %s", (unsigned) req->content_len, part->label);
	esp_ota_handle_t handle = 0;
	esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "ota begin: %s", esp_err_to_name(err));
		return send_err(req, "500 Internal Server Error", "OTA begin failed");
	}
	char buf[2048];
	size_t left = req->content_len;
	bool ok = true;
	while (left > 0) {
		size_t want = left < sizeof buf ? left : sizeof buf;
		int r = httpd_req_recv(req, buf, want);
		if (r <= 0) {
			if (r == HTTPD_SOCK_ERR_TIMEOUT)
				continue;
			ok = false;
			break;
		}
		err = esp_ota_write(handle, buf, (size_t) r);
		if (err != ESP_OK) {
			ESP_LOGE(TAG, "ota write: %s", esp_err_to_name(err));
			ok = false;
			break;
		}
		left -= (size_t) r;
	}
	if (!ok) {
		esp_ota_abort(handle);
		return send_err(req, "500 Internal Server Error", "OTA write failed");
	}
	err = esp_ota_end(handle);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "ota end: %s", esp_err_to_name(err));
		return send_err(req, "400 Bad Request", "invalid firmware image");
	}
	err = esp_ota_set_boot_partition(part);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "ota set boot: %s", esp_err_to_name(err));
		return send_err(req, "500 Internal Server Error", "could not select OTA partition");
	}
	ESP_LOGI(TAG, "OTA complete; rebooting into %s", part->label);
	send_json_str(req, "200 OK", "{\"ok\":true,\"rebooting\":true}");
	xTaskCreate(reboot_task, "reboot", 2048, NULL, 3, NULL);
	return ESP_OK;
}

/* ------------------------------------------------------------------------- */
/* WebSocket screen mirror and key input                                     */
/* ------------------------------------------------------------------------- */

static void frame_hook(int y0, int y1, const uint8_t *indices, void *ctx)
{
	(void) ctx;
	if (s_ws_fd < 0 || s_pending == NULL)
		return;
	int row = y0;
	xSemaphoreTake(s_pending_lock, portMAX_DELAY);
	while (row < y1) {
		int band = row / 16;
		int end = (band + 1) * 16;
		if (end > y1) end = y1;
		memcpy(s_pending + (size_t) row * 320, indices + (size_t) (row - y0) * 320,
		       (size_t) (end - row) * 320);
		if (band < 15)
			s_dirty_mask |= (uint16_t) (1u << band);
		row = end;
	}
	xSemaphoreGive(s_pending_lock);
	if (s_push_task != NULL)
		xTaskNotifyGive(s_push_task);
}

/* httpd_ws_send_frame_async() calls send() once. httpd sets SO_SNDTIMEO, and
 * lwIP then turns a blocking send into a partial write: a 77 KB full-screen
 * frame would be truncated at the TCP send buffer. Build the server->client
 * unmasked frame header ourselves and loop until every byte is queued. */
static esp_err_t ws_send_all_locked(int fd, const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *) data;

	while (len > 0) {
		int r = httpd_socket_send(s_ws_httpd, fd, (const char *) p, len, 0);
		if (r <= 0)
			return ESP_FAIL;
		p += r;
		len -= (size_t) r;
	}
	return ESP_OK;
}

static esp_err_t ws_send_locked(int fd, httpd_ws_type_t type, const void *data, size_t len)
{
	uint8_t hdr[10];
	size_t hlen;

	hdr[0] = (uint8_t) (0x80 | ((uint8_t) type & 0x0f));
	if (len <= 125) {
		hdr[1] = (uint8_t) len;
		hlen = 2;
	} else if (len <= 0xffff) {
		hdr[1] = 126;
		hdr[2] = (uint8_t) (len >> 8);
		hdr[3] = (uint8_t) len;
		hlen = 4;
	} else {
		hdr[1] = 127;
		for (int i = 0; i < 8; i++)
			hdr[2 + i] = (uint8_t) ((uint64_t) len >> (8 * (7 - i)));
		hlen = 10;
	}
	xSemaphoreTake(s_ws_send_lock, portMAX_DELAY);
	esp_err_t err = ESP_FAIL;
	if (s_ws_httpd != NULL && s_ws_fd == fd &&
	    httpd_ws_get_fd_info(s_ws_httpd, fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
		err = ws_send_all_locked(fd, hdr, hlen);
		if (err == ESP_OK && len > 0 && data != NULL)
			err = ws_send_all_locked(fd, data, len);
	}
	xSemaphoreGive(s_ws_send_lock);
	return err;
}

static void ws_send_text(int fd, const char *text)
{
	ws_send_locked(fd, HTTPD_WS_TYPE_TEXT, text, strlen(text));
}

static void ws_handle_text(const char *msg)
{
	char t[16], kbuf[16];
	int64_t v;

	if (json_string(msg, "t", t, sizeof t)) {
		if (strcmp(t, "key") == 0 && json_int64(msg, "k", &v)) {
			ce_input_push_key((int) v);
		} else if (strcmp(t, "ping") == 0 && json_int64(msg, "id", &v)) {
			char out[96];
			snprintf(out, sizeof out, "{\"t\":\"pong\",\"id\":%lld,\"ms\":%lld}",
			         (long long) v, (long long) (esp_timer_get_time() / 1000));
			int fd = s_ws_fd;
			if (fd >= 0)
				ws_send_text(fd, out);
		} else if (strcmp(t, "time") == 0 && json_int64(msg, "epoch", &v)) {
			if (v >= 1577836800LL)
				ce_time_set_epoch((time_t) v);
		} else if (strcmp(t, "full") == 0) {
			s_ws_full = true;
			if (s_push_task != NULL)
				xTaskNotifyGive(s_push_task);
		}
	} else if (json_string(msg, "type", t, sizeof t)) {
		if (strcmp(t, "key") == 0 && json_int64(msg, "k", &v))
			ce_input_push_key((int) v);
	} else if (json_int64(msg, "k", &v)) {
		ce_input_push_key((int) v);
	}
	(void) kbuf;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
	int fd = httpd_req_to_sockfd(req);
	if (httpd_ws_get_fd_info(req->handle, fd) != HTTPD_WS_CLIENT_WEBSOCKET)
		return ESP_ERR_NOT_FOUND;

	xSemaphoreTake(s_ws_send_lock, portMAX_DELAY);
	int old = s_ws_fd;
	s_ws_fd = fd;
	s_ws_full = true;
	xSemaphoreGive(s_ws_send_lock);
	if (old >= 0 && old != fd) {
		httpd_ws_frame_t cl;
		memset(&cl, 0, sizeof cl);
		cl.type = HTTPD_WS_TYPE_CLOSE;
		xSemaphoreTake(s_ws_send_lock, portMAX_DELAY);
		httpd_ws_send_frame_async(req->handle, old, &cl);
		xSemaphoreGive(s_ws_send_lock);
	}
	if (s_push_task != NULL)
		xTaskNotifyGive(s_push_task);
	ESP_LOGI(TAG, "WebSocket client connected (fd=%d)", fd);

	for (;;) {
		httpd_ws_frame_t pkt;
		memset(&pkt, 0, sizeof pkt);
		esp_err_t err = httpd_ws_recv_frame(req, &pkt, 0);
		if (err != ESP_OK) {
			ESP_LOGD(TAG, "ws recv header: %s", esp_err_to_name(err));
			break;
		}
		if (pkt.type == HTTPD_WS_TYPE_CLOSE)
			break;
		if (pkt.type == HTTPD_WS_TYPE_PING) {
			uint8_t *p = NULL;
			if (pkt.len > 0 && pkt.len <= 125) {
				p = calloc(1, pkt.len);
				if (p != NULL) {
					pkt.payload = p;
					if (httpd_ws_recv_frame(req, &pkt, pkt.len) != ESP_OK) {
						free(p);
						break;
					}
					ws_send_locked(fd, HTTPD_WS_TYPE_PONG, p, pkt.len);
					free(p);
				}
			} else {
				ws_send_locked(fd, HTTPD_WS_TYPE_PONG, NULL, 0);
			}
			continue;
		}
		if (pkt.type == HTTPD_WS_TYPE_PONG) {
			if (pkt.len > 0 && pkt.len <= 256) {
				uint8_t tmp[256];
				pkt.payload = tmp;
				httpd_ws_recv_frame(req, &pkt, pkt.len);
			}
			continue;
		}
		if (pkt.type != HTTPD_WS_TYPE_TEXT) {
			if (pkt.len > 0) {
				/* drain payload of unknown/binary frames up to 1 KiB */
				if (pkt.len <= 1024) {
					uint8_t tmp[1024];
					pkt.payload = tmp;
					httpd_ws_recv_frame(req, &pkt, pkt.len);
				} else {
					break;
				}
			}
			continue;
		}
		if (pkt.len == 0)
			continue;
		if (pkt.len > 1024) {
			ESP_LOGW(TAG, "ws text frame too large: %u", (unsigned) pkt.len);
			break;
		}
		char *buf = calloc(1, pkt.len + 1);
		if (buf == NULL)
			break;
		pkt.payload = (uint8_t *) buf;
		err = httpd_ws_recv_frame(req, &pkt, pkt.len);
		if (err == ESP_OK)
			ws_handle_text(buf);
		free(buf);
		if (err != ESP_OK)
			break;
	}

	xSemaphoreTake(s_ws_send_lock, portMAX_DELAY);
	if (s_ws_fd == fd)
		s_ws_fd = -1;
	xSemaphoreGive(s_ws_send_lock);
	ESP_LOGI(TAG, "WebSocket client disconnected (fd=%d)", fd);
	return ESP_OK;
}

static void push_task(void *arg)
{
	(void) arg;
	uint16_t *pal565 = malloc(256 * sizeof(uint16_t));
	if (pal565 == NULL)
		pal565 = heap_caps_malloc(256 * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
	for (;;) {
		ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(300));
		int fd = s_ws_fd;
		if (fd < 0 || pal565 == NULL || s_txbuf == NULL || s_send == NULL)
			continue;
		bool full = false;
		uint16_t mask = 0;

		if (s_ws_full) {
			s_ws_full = false;
			xSemaphoreTake(s_pending_lock, portMAX_DELAY);
			s_dirty_mask = 0;
			xSemaphoreGive(s_pending_lock);
			ce_screen_snapshot(s_send, pal565);
			full = true;
			mask = 0x7fff;
		} else {
			xSemaphoreTake(s_pending_lock, portMAX_DELAY);
			mask = s_dirty_mask;
			if (mask != 0) {
				s_dirty_mask = 0;
				for (int b = 0; b < 15; b++) {
					if (mask & (1u << b))
						memcpy(s_send + (size_t) b * 16 * 320,
						       s_pending + (size_t) b * 16 * 320, 16 * 320);
				}
			}
			xSemaphoreGive(s_pending_lock);
			if (mask == 0)
				continue;
			ce_screen_snapshot_palette(pal565);
		}

		/* RGB888 palette (first 128 entries) + header + dirty bands. */
		int nbands = 0;
		for (int b = 0; b < 15; b++)
			if (mask & (1u << b)) nbands++;
		uint8_t *p = s_txbuf;
		*p++ = 'C'; *p++ = 'E'; *p++ = 'S'; *p++ = '1';
		*p++ = 1;            /* frame type: screen */
		*p++ = 16;           /* rows per band */
		*p++ = (uint8_t) nbands;
		*p++ = full ? 1 : 0; /* flags: bit0 full frame */
		*p++ = 128; *p++ = 0;/* palette entries */
		*p++ = 0; *p++ = 0;
		for (int i = 0; i < 128; i++) {
			uint16_t c = pal565[i];
			*p++ = (uint8_t) (((c >> 11) & 31) * 255 / 31);
			*p++ = (uint8_t) (((c >> 5) & 63) * 255 / 63);
			*p++ = (uint8_t) ((c & 31) * 255 / 31);
		}
		for (int b = 0; b < 15; b++) {
			if (!(mask & (1u << b)))
				continue;
			*p++ = (uint8_t) b;
			memcpy(p, s_send + (size_t) b * 16 * 320, 16 * 320);
			p += 16 * 320;
		}
		size_t len = (size_t) (p - s_txbuf);
		if (ws_send_locked(fd, HTTPD_WS_TYPE_BINARY, s_txbuf, len) != ESP_OK) {
			xSemaphoreTake(s_ws_send_lock, portMAX_DELAY);
			if (s_ws_fd == fd)
				s_ws_fd = -1;
			xSemaphoreGive(s_ws_send_lock);
			ESP_LOGW(TAG, "ws send failed; dropping client fd=%d", fd);
		}
	}
}

/* ------------------------------------------------------------------------- */
/* Startup                                                                   */
/* ------------------------------------------------------------------------- */

const char *ce_web_version(void) { return CE_FW_VERSION; }

esp_err_t ce_web_start(void)
{
	if (s_started)
		return ESP_OK;

	s_cfg_lock = xSemaphoreCreateMutex();
	s_net_lock = xSemaphoreCreateMutex();
	s_ws_send_lock = xSemaphoreCreateMutex();
	s_pending_lock = xSemaphoreCreateMutex();
	if (s_cfg_lock == NULL || s_net_lock == NULL || s_ws_send_lock == NULL || s_pending_lock == NULL)
		return ESP_ERR_NO_MEM;

	load_cfg();
	memset(&s_net, 0, sizeof s_net);
	ce_ui_set_net_handlers(ui_net_status, ce_web_toggle_mode);

	/* Screen mirror buffers live in PSRAM. */
	s_pending = heap_caps_malloc(320 * 240, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_send = heap_caps_malloc(320 * 240, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_txbuf = heap_caps_malloc(12 + 384 + 15 * (1 + 16 * 320), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (s_pending == NULL || s_send == NULL || s_txbuf == NULL) {
		ESP_LOGE(TAG, "no PSRAM for screen mirror buffers");
		return ESP_ERR_NO_MEM;
	}
	ce_screen_set_frame_hook(frame_hook, NULL);

	ESP_ERROR_CHECK(esp_netif_init());
	esp_err_t err = esp_event_loop_create_default();
	if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
		ESP_LOGE(TAG, "event loop: %s", esp_err_to_name(err));
		return err;
	}
	s_ap_netif = esp_netif_create_default_wifi_ap();
	s_sta_netif = esp_netif_create_default_wifi_sta();
	wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
	err = esp_wifi_init(&wcfg);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "wifi init: %s", esp_err_to_name(err));
		return err;
	}
	esp_wifi_set_storage(WIFI_STORAGE_RAM);
	esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
	esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);

	static const httpd_uri_t routes[] = {
		{ .uri = "/", .method = HTTP_GET, .handler = root_handler },
		{ .uri = "/api/status", .method = HTTP_GET, .handler = status_handler },
		{ .uri = "/api/time*", .method = HTTP_GET, .handler = time_handler },
		{ .uri = "/api/time*", .method = HTTP_POST, .handler = time_handler },
		{ .uri = "/api/settings*", .method = HTTP_GET, .handler = settings_handler },
		{ .uri = "/api/settings*", .method = HTTP_POST, .handler = settings_handler },
		{ .uri = "/api/wifi*", .method = HTTP_GET, .handler = wifi_handler },
		{ .uri = "/api/wifi*", .method = HTTP_POST, .handler = wifi_handler },
		{ .uri = "/api/files*", .method = HTTP_GET, .handler = files_handler },
		{ .uri = "/api/files*", .method = HTTP_POST, .handler = files_handler },
		{ .uri = "/api/files*", .method = HTTP_DELETE, .handler = files_handler },
		{ .uri = "/api/file*", .method = HTTP_GET, .handler = file_download_handler },
		{ .uri = "/api/ota*", .method = HTTP_POST, .handler = ota_handler },
	};
	/* WebSocket lives on its own httpd task/port: a connected WS handler
	 * blocks its server loop for the lifetime of the socket, so it must not
	 * share the task that serves /api/files and /api/ota. */
	static const httpd_uri_t ws_route = {
		.uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true
	};
	httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
	hcfg.max_uri_handlers = 18;
	hcfg.lru_purge_enable = true;
	hcfg.stack_size = 6144;
	hcfg.recv_wait_timeout = 5;
	hcfg.send_wait_timeout = 5;
	hcfg.uri_match_fn = httpd_uri_match_wildcard;
	ESP_LOGI(TAG, "before httpd: internal free %u KB (largest %u KB), PSRAM free %u KB",
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
	         (unsigned) (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
	err = httpd_start(&s_httpd, &hcfg);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "httpd start: %s", esp_err_to_name(err));
		s_httpd = NULL;
		return err;
	}
	for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++)
		httpd_register_uri_handler(s_httpd, &routes[i]);

	httpd_config_t wcfg_http = HTTPD_DEFAULT_CONFIG();
	wcfg_http.server_port = 81;
	wcfg_http.ctrl_port = 32769; /* second httpd must not reuse the default 32768 */
	wcfg_http.max_uri_handlers = 2;
	wcfg_http.lru_purge_enable = true;
	wcfg_http.stack_size = 5120;
	wcfg_http.recv_wait_timeout = 10;
	wcfg_http.send_wait_timeout = 5;
	err = httpd_start(&s_ws_httpd, &wcfg_http);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "ws httpd start: %s", esp_err_to_name(err));
		s_ws_httpd = NULL;
	} else {
		httpd_register_uri_handler(s_ws_httpd, &ws_route);
	}

	if (xTaskCreatePinnedToCoreWithCaps(push_task, "ce_web_push", 6144, NULL, 4, &s_push_task, 0,
	                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
		ESP_LOGW(TAG, "push task create failed");
	ESP_LOGI(TAG, "free heap after WiFi/httpd: internal %u KB, PSRAM %u KB",
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
	wifi_apply_config();

	s_started = true;
	ESP_LOGI(TAG, "web server ready: v%s, mode=%s, url=http://%s/",
	         CE_FW_VERSION, s_cfg.mode ? "STA" : "AP",
	         s_net.ip[0] ? s_net.ip : "192.168.4.1");
	return ESP_OK;
}
