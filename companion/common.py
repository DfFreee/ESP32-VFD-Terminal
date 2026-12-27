# -*- coding: utf-8 -*-
"""GP1247AI PC Companion — shared zero-dependency helpers (Python 3 stdlib only)."""
from __future__ import annotations

import copy
import json
import os
import re
import shutil
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent
DEFAULT_CONFIG_PATH = BASE_DIR / "config.json"
EXAMPLE_CONFIG_PATH = BASE_DIR / "config.example.json"
DEFAULT_STATE_PATH = BASE_DIR / "state.json"

DEFAULT_CONFIG = {
    "vfd_ip": "vfd.local",
    "timeout_sec": 3.0,
    "notify_bridge": {
        "enabled": True,
        "poll_interval_sec": 1.0,
        "cooldown_sec": 3.0,
        "allow_apps": [],
        "ignore_apps": [
            "Windows.SystemToast.SecurityAndMaintenance",
            "Microsoft.Windows.Shell",
        ],
        "ai_done_keywords": [
            "完成", "完工", "finished", "completed", "done", "succeeded", "ready", "PASS",
        ],
        "alert_keywords": [
            "失败", "错误", "error", "failed", "异常", "余额不足",
        ],
        "default_priority": 0,
        "default_melody": 0,
    },
    "dorm_power": {
        "enabled": False,
        "interval_min": 30,
        "card_slot": 0,
        "low_threshold_yuan": 15.0,
        "url": "",
        "method": "POST",
        "headers": {},
        "cookie": "",
        "body": {},
        "json_path_balance": "data.balance",
        "regex_balance": "",
        "unit": "元",
        "badge": "电费",
        "title": "宿舍电费",
    },
}

FIRMWARE_LIMITS = {"source": 15, "title": 47, "body": 95}


def safe_print(*args, **kwargs):
    """Print without crashing on Windows GBK consoles encountering emoji/rare glyphs."""
    text = " ".join(str(a) for a in args)
    stream = kwargs.get("file", sys.stdout)
    try:
        print(text, **kwargs)
    except UnicodeEncodeError:
        enc = getattr(stream, "encoding", None) or "utf-8"
        clean = text.encode(enc, "replace").decode(enc, "replace")
        print(clean, **kwargs)


def log(module, message):
    safe_print("[{}] [{}] {}".format(time.strftime("%Y-%m-%d %H:%M:%S"), module, message), flush=True)


def deep_merge(base, override):
    if isinstance(base, dict) and isinstance(override, dict):
        out = copy.deepcopy(base)
        for k, v in override.items():
            if k in out and isinstance(out[k], dict) and isinstance(v, dict):
                out[k] = deep_merge(out[k], v)
            else:
                out[k] = copy.deepcopy(v)
        return out
    return copy.deepcopy(override)


def ensure_config(config_path=None, logger=None):
    """Return config dict; auto-bootstrap config.json from config.example.json if absent."""
    path = Path(config_path).resolve() if config_path else DEFAULT_CONFIG_PATH
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        if EXAMPLE_CONFIG_PATH.exists():
            shutil.copyfile(EXAMPLE_CONFIG_PATH, path)
        else:
            path.write_text(json.dumps(DEFAULT_CONFIG, ensure_ascii=False, indent=2), encoding="utf-8")
        msg = "未找到配置文件，已自动生成 {}（请按需修改）".format(path.name)
        if logger:
            logger(msg)
        else:
            log("config", msg)
    try:
        raw = json.loads(path.read_text(encoding="utf-8-sig"))
    except Exception:
        raw = {}
    return deep_merge(DEFAULT_CONFIG, raw if isinstance(raw, dict) else {})


def save_json_atomic(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
    os.replace(str(tmp), str(path))


def load_state(path=None):
    path = Path(path) if path else DEFAULT_STATE_PATH
    if not path.exists():
        return {}
    try:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        return data if isinstance(data, dict) else {}
    except Exception:
        return {}


def truncate_utf8(text, max_bytes):
    """Trim to max UTF-8 bytes without cutting a multi-byte codepoint (matches firmware)."""
    s = str(text or "").strip()
    b = s.encode("utf-8")
    if len(b) <= max_bytes:
        return s
    cut = b[:max_bytes]
    while cut:
        try:
            return cut.decode("utf-8").strip()
        except UnicodeDecodeError:
            cut = cut[:-1]
    return ""


def sanitize_notify_text(text):
    """FW-COMP-03: strip <0x20/0x7F control chars (newlines/tabs) to spaces; never draw '?' on VFD."""
    s = str(text if text is not None else "")
    s = re.sub(r"[\x00-\x1f\x7f]+", " ", s)
    return s


def effective_notify_fields(source, title, body, priority=0, melody=0):
    def clamp_int(v, lo, hi, default=0):
        try:
            return max(lo, min(hi, int(v)))
        except Exception:
            return default
    source = sanitize_notify_text(source)
    title = sanitize_notify_text(title)
    body = sanitize_notify_text(body)
    s = truncate_utf8(source if str(source or "").strip() else "Companion", FIRMWARE_LIMITS["source"])
    t = truncate_utf8(title, FIRMWARE_LIMITS["title"])
    b = truncate_utf8(body, FIRMWARE_LIMITS["body"])
    try:
        p = max(0, min(1, int(priority)))
    except Exception:
        p = 0
    try:
        m = max(0, min(3, int(melody)))
    except Exception:
        m = 0
    return {"source": s, "title": t, "body": b, "priority": str(p), "melody": str(m)}


def base_url(vfd_ip_or_url):
    s = str(vfd_ip_or_url or "").strip()
    if not s:
        s = DEFAULT_CONFIG["vfd_ip"]
    if not re.match(r"^https?://", s, re.I):
        s = "http://" + s
    return s.rstrip("/")


def post_form(vfd_ip_or_url, path, fields, timeout=3.0):
    """POST application/x-www-form-urlencoded to the ESP32 (firmware-compatible fields)."""
    url = base_url(vfd_ip_or_url) + path
    # FW-COMP-03 fallback: clean notify text fields before every push (all callers)
    if isinstance(fields, dict) and any(k in fields for k in ("source", "title", "body")):
        fields = dict(fields)
        for k in ("source", "title", "body"):
            if k in fields:
                fields[k] = sanitize_notify_text(fields[k])
    data = urllib.parse.urlencode(fields).encode("utf-8")
    # FW-COMP-04: VFD is local/LAN -> bypass any HTTP_PROXY env (vfd.local is not in NO_PROXY);
    # also retry transient Windows WSAEACCES WinError 10013 socket bursts (ephemeral port/WFP hiccup).
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    attempts = 16
    for attempt in range(attempts):
        req = urllib.request.Request(
            url,
            data=data,
            method="POST",
            headers={
                "Content-Type": "application/x-www-form-urlencoded",
                "User-Agent": "GP1247AI-Companion/1.0",
            },
        )
        try:
            with opener.open(req, timeout=timeout) as resp:
                text = resp.read().decode("utf-8", "replace")
                return resp.status, text
        except urllib.error.HTTPError as e:
            try:
                body = e.read().decode("utf-8", "replace")
            except Exception:
                body = ""
            return e.code, body
        except Exception as e:
            reason = getattr(e, "reason", e)
            is_10013 = (getattr(reason, "winerror", None) == 10013) or ("10013" in str(reason)) or ("WinError 10013" in str(e))
            if is_10013 and attempt < attempts - 1:
                time.sleep(0.04)
                continue
            raise


def fetch_url_response(dorm_cfg, timeout=8.0):
    """Fetch the configured dorm power API (JSON POST or arbitrary method/headers/cookie)."""
    url = str(dorm_cfg.get("url") or "").strip()
    if not url:
        raise ValueError("dorm_power.url 未配置（请按 README 用 F12 抓包填入）")
    method = str(dorm_cfg.get("method") or "POST").upper()
    headers = {}
    raw_headers = dorm_cfg.get("headers") or {}
    if isinstance(raw_headers, dict):
        for k, v in raw_headers.items():
            if k:
                headers[str(k)] = str(v)
    cookie = str(dorm_cfg.get("cookie") or "").strip()
    if cookie and not any(k.lower() == "cookie" for k in headers):
        headers["Cookie"] = cookie
    headers.setdefault("User-Agent", "GP1247AI-Companion/1.0")
    body_obj = dorm_cfg.get("body")
    if body_obj is None:
        body_obj = {}
    data = None
    if method in ("POST", "PUT", "PATCH", "DELETE"):
        if isinstance(body_obj, (dict, list)):
            data = json.dumps(body_obj, ensure_ascii=False).encode("utf-8")
        elif isinstance(body_obj, str):
            data = body_obj.encode("utf-8")
        else:
            data = json.dumps(body_obj, ensure_ascii=False).encode("utf-8")
        if not any(k.lower() == "content-type" for k in headers) and len(data) > 0:
            headers["Content-Type"] = "application/json"
    else:
        if isinstance(body_obj, dict) and body_obj:
            q = urllib.parse.urlencode({k: "" if v is None else v for k, v in body_obj.items()})
            url = url + ("&" if "?" in url else "?") + q
    # FW-COMP-04: bypass HTTP_PROXY env and retry transient WinError 10013 socket bursts
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    attempts = 16
    for attempt in range(attempts):
        req = urllib.request.Request(url, data=data, method=method, headers=headers)
        try:
            with opener.open(req, timeout=timeout) as resp:
                return resp.status, resp.read().decode("utf-8", "replace")
        except Exception as e:
            reason = getattr(e, "reason", e)
            is_10013 = (getattr(reason, "winerror", None) == 10013) or ("10013" in str(reason)) or ("WinError 10013" in str(e))
            if is_10013 and attempt < attempts - 1:
                time.sleep(0.04)
                continue
            raise


def parse_balance(response_text, dorm_cfg):
    """Parse balance float via regex_balance (priority) or dot-path json_path_balance."""
    regex = str(dorm_cfg.get("regex_balance") or "").strip()
    if regex:
        m = re.search(regex, response_text, re.S)
        if not m:
            raise ValueError("regex_balance 未匹配到余额（请检查正则/响应）")
        raw = m.group(1) if (m.lastindex and m.lastindex >= 1) else m.group(0)
    else:
        path = str(dorm_cfg.get("json_path_balance") or "data.balance").strip()
        obj = json.loads(response_text)
        cur = obj
        for part in [p for p in path.split(".") if p != ""]:
            if isinstance(cur, list):
                cur = cur[int(part)]
            elif isinstance(cur, dict):
                if part not in cur:
                    raise KeyError("json_path_balance 找不到路径: {}".format(path))
                cur = cur[part]
            else:
                raise KeyError("json_path_balance 无法继续解析: {}".format(path))
        raw = cur
    if isinstance(raw, bool) or raw is None:
        raise ValueError("余额字段为空或类型非法")
    if isinstance(raw, (int, float)):
        return float(raw)
    text = str(raw).strip().replace(",", "").replace("，", "")
    text = re.sub(r"[元￥¥RMBrmb\s]", "", text)
    m = re.search(r"-?\d+(?:\.\d+)?", text)
    if not m:
        raise ValueError("无法从余额内容提取数字: {!r}".format(raw))
    return float(m.group(0))
