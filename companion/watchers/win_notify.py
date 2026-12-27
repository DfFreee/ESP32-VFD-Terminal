# -*- coding: utf-8 -*-
"""Windows native notification read-only bridge for GP1247AI VFD.

Zero third-party dependencies (sqlite3 / xml.etree / urllib / json only).
Never opens wpndatabase.db writable: prefers sqlite mode=ro URI, falls back to a
private temp snapshot of db + -wal + -shm on lock, then cleans it up.
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import sqlite3
import sys
import tempfile
import time
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import common  # noqa: E402

APP_ALIASES = [
    ("microsoft.windows.explorer", "Explorer"),
    ("microsoftwindows.client.webexperience", "Widgets"),
    ("microsoft.windowsstore", "Store"),
    ("microsoft.windows.security", "Security"),
    ("microsoft.windows.shellexperiencehost", "Shell"),
    ("systemtoast.securityandmaintenance", "Security"),
    ("microsoft.edge", "Edge"),
    ("google.chrome", "Chrome"),
    ("microsoft.yourphone", "Phone"),
    ("com.stablyai.orca", "Orca"),
    ("com.lenovo.readyfor", "ReadyFor"),
    ("microsoft.screensketch", "截图"),
    ("antigravity", "Antigravity"),
    ("kaspersky", "Kaspersky"),
    ("steam", "Steam"),
    ("wechat", "WeChat"),
    ("weixin", "WeChat"),
    ("qq.exe", "QQ"),
]

BASE_NOTIFY_SQL = """
SELECT n.Id, n.ArrivalTime, COALESCE(h.PrimaryId, ''), n.Payload
FROM Notification n
LEFT JOIN NotificationHandler h ON n.HandlerId = h.RecordId
"""


def default_wpn_db_path():
    local = os.environ.get("LOCALAPPDATA") or str(Path.home() / "AppData" / "Local")
    return Path(local) / "Microsoft" / "Windows" / "Notifications" / "wpndatabase.db"


def clean_app_name(primary_id):
    raw = str(primary_id or "").strip()
    if not raw:
        return "Unknown"
    low = raw.lower()
    for token, alias in APP_ALIASES:
        if token in low:
            return alias
    base = raw.split("!")[-1] if "!" in raw else raw
    if "/" in base or "\\" in base:
        base = re.split(r"[\\/]", base)[-1]
    if base.lower().endswith(".exe"):
        base = base[:-4]
    base = re.sub(r"_[a-z0-9]{13}$", "", base, flags=re.I)
    base = base.replace("Microsoft.Windows.", "").replace("MicrosoftWindows.", "")
    base = re.sub(r"[^A-Za-z0-9._ -]+", " ", base).strip(" ._-")
    if not base:
        base = "Unknown"
    return base[:15]


def _decode_payload(payload):
    if payload is None:
        return ""
    if isinstance(payload, (bytes, bytearray, memoryview)):
        return bytes(payload).decode("utf-8-sig", "replace").replace("\x00", "")
    return str(payload).replace("\x00", "")


def parse_payload_texts(payload):
    """Extract all XML <text> nodes in order (first line=title, rest=body)."""
    raw = _decode_payload(payload).strip()
    if not raw:
        return []
    texts = []
    try:
        root = ET.fromstring(raw)
        for elem in root.iter():
            tag = str(elem.tag).rsplit("}", 1)[-1].lower()
            if tag == "text":
                txt = "".join(elem.itertext()).strip()
                if txt:
                    texts.append(txt)
        return texts
    except Exception:
        pass
    # Fallback for multiple XML docs / slightly malformed payloads
    for m in re.finditer(r"<(?:\w+:)?text\b[^>]*>(.*?)</(?:\w+:)?text>", raw, flags=re.I | re.S):
        import html
        txt = re.sub(r"<[^>]+>", "", m.group(1))
        txt = html.unescape(txt).strip()
        if txt:
            texts.append(txt)
    return texts


def _read_direct_ro(db_path, sql, params=()):
    uri = Path(db_path).resolve().as_uri() + "?mode=ro"
    con = sqlite3.connect(uri, uri=True, timeout=0.35)
    try:
        con.execute("PRAGMA query_only=ON")
        cur = con.execute(sql, params)
        return cur.fetchall()
    finally:
        con.close()


def _read_snapshot_copy(db_path, sql, params=()):
    src = Path(db_path)
    tmpdir = tempfile.mkdtemp(prefix="vfd_wpn_snap_")
    try:
        dst = Path(tmpdir) / src.name
        shutil.copyfile(str(src), str(dst))
        for suf in ("-wal", "-shm"):
            sp = Path(str(src) + suf)
            if sp.exists():
                try:
                    shutil.copyfile(str(sp), str(dst) + suf)
                except OSError:
                    pass
        con = sqlite3.connect(str(dst), timeout=1.0)
        try:
            con.execute("PRAGMA query_only=ON")
            cur = con.execute(sql, params)
            return cur.fetchall()
        finally:
            con.close()
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def _read_rows(db_path, sql, params=(), force_copy=False):
    if not Path(db_path).exists():
        raise FileNotFoundError("通知数据库不存在: {}".format(db_path))
    if force_copy:
        return _read_snapshot_copy(db_path, sql, params)
    try:
        return _read_direct_ro(db_path, sql, params)
    except (sqlite3.OperationalError, sqlite3.DatabaseError):
        # WPN service briefly locked the DB -> snapshot db + wal + shm safely
        return _read_snapshot_copy(db_path, sql, params)


def get_baseline(db_path, force_copy=False):
    rows = _read_rows(
        db_path,
        "SELECT COALESCE(MAX(Id), 0), COALESCE(MAX(ArrivalTime), 0) FROM Notification",
        force_copy=force_copy,
    )
    if not rows:
        return 0, 0
    return int(rows[0][0] or 0), int(rows[0][1] or 0)


def fetch_notifications(db_path, since_id=None, force_copy=False):
    sql = BASE_NOTIFY_SQL
    params = ()
    if since_id is not None:
        sql += " WHERE n.Id > ?"
        params = (int(since_id),)
    sql += " ORDER BY n.Id ASC"
    rows = _read_rows(db_path, sql, params, force_copy=force_copy)
    out = []
    for r in rows:
        out.append({
            "id": int(r[0] or 0),
            "arrival": int(r[1] or 0),
            "primary_id": str(r[2] or ""),
            "payload": r[3],
        })
    return out


def desensitize(text, max_len=44):
    s = re.sub(r"[\r\n\t]+", " ", str(text or "")).strip()
    s = re.sub(r"[\w.+-]+@[\w.-]+", "***@***", s)
    s = re.sub(r"(?i)\b(code|token|cookie|session|openid|auth|password|pwd)\s*[=:]\s*\S+", r"\1=***", s)
    s = re.sub(r"\b\d{6,}\b", "***", s)
    s = re.sub(r"[A-Za-z0-9_\-]{24,}", "***", s)
    if len(s) > max_len:
        s = s[:max_len - 1] + "…"
    return s


def list_apps(db_path=None, force_copy=False, out=None):
    """Read-only list recent local notification source apps + 5 sanitized previews each."""
    db = Path(db_path) if db_path else default_wpn_db_path()
    out = out or sys.stdout
    rows = _read_rows(
        db,
        """
        SELECT n.Id, n.ArrivalTime, COALESCE(h.PrimaryId, ''), n.Payload
        FROM Notification n
        LEFT JOIN NotificationHandler h ON n.HandlerId = h.RecordId
        ORDER BY n.Id DESC
        LIMIT 300
        """,
        force_copy=force_copy,
    )
    groups = {}
    order = []
    for nid, arr, pid, payload in rows:
        raw_pid = str(pid or "(unknown)")
        if raw_pid not in groups:
            groups[raw_pid] = []
            order.append(raw_pid)
        if len(groups[raw_pid]) >= 5:
            continue
        texts = parse_payload_texts(payload)
        if not texts:
            continue
        preview = " / ".join(desensitize(t) for t in texts[:2])
        groups[raw_pid].append((int(nid), preview))
    common.safe_print("本机最近通知来源 App（只读，共 {} 类 / 扫描 {} 条记录）".format(len(order), len(rows)), file=out)
    if not order:
        common.safe_print("（暂无通知记录）", file=out)
        return groups
    for raw_pid in order:
        clean = clean_app_name(raw_pid)
        common.safe_print("\n- {}  ->  [{}]".format(raw_pid, clean), file=out)
        items = groups[raw_pid]
        if not items:
            common.safe_print("    （最近 5 条均无文本内容）", file=out)
        for nid, prev in items:
            common.safe_print("    #{} | {}".format(nid, prev), file=out)
    return groups


def _contains_any(text, keywords):
    low = str(text or "").lower()
    for kw in keywords or []:
        k = str(kw or "").strip().lower()
        if k and k in low:
            return True
    return False


class WinNotifyWatcher:
    def __init__(self, config=None, config_path=None, db_path=None, dry_run=False,
                 logger=None, poster=None, monotonic=None):
        self.config_path = Path(config_path).resolve() if config_path else (None if config is not None else common.DEFAULT_CONFIG_PATH)
        self.cfg = config if config is not None else common.ensure_config(config_path, logger)
        self.nb = self.cfg.get("notify_bridge", {})
        self._cfg_stat = self._config_stat()
        self.db_path = Path(db_path) if db_path else default_wpn_db_path()
        self.dry_run = bool(dry_run)
        self.logger = logger or (lambda msg: common.log("notify", msg))
        self._poster = poster
        self.monotonic = monotonic or time.monotonic
        self.last_id = 0
        self.last_arrival = 0
        self.primed = False
        self.last_seen = {}
        self.sent_count = 0
        # FW-COMP-03: bounded offline retry buffer (newest 8 entries, max 3 retries each, drop stale)
        self.retry_queue = []
        self.RETRY_MAX_ITEMS = 8
        self.RETRY_MAX_ATTEMPTS = 3
        self.RETRY_MAX_AGE_SEC = 600.0

    def _config_stat(self):
        try:
            st = Path(self.config_path).stat()
            return (st.st_mtime_ns, st.st_size)
        except Exception:
            return None

    def reload_config_if_changed(self):
        """FW-COMP-03: watch config.json mtime and hot-reload vfd_ip/allow/ignore/poll/enabled."""
        if not self.config_path:
            return False
        stat = self._config_stat()
        if stat is None or stat == self._cfg_stat:
            return False
        self._cfg_stat = stat
        try:
            fresh = common.ensure_config(self.config_path, self.logger)
        except Exception as e:
            self.logger("配置热重载失败（沿用旧配置）: {}".format(e))
            return False
        self.cfg = fresh
        self.nb = fresh.get("notify_bridge", {}) if isinstance(fresh.get("notify_bridge"), dict) else {}
        self.logger("配置已热重载: vfd_ip={} enabled={} poll={}s".format(
            fresh.get("vfd_ip"), self.nb.get("enabled", True), self.nb.get("poll_interval_sec", 1.0)))
        return True

    def _post(self, fields):
        if self._poster is not None:
            return self._poster(fields)
        timeout = float(self.cfg.get("timeout_sec", 3.0) or 3.0)
        return common.post_form(self.cfg.get("vfd_ip", ""), "/api/notify", fields, timeout=timeout)

    def prime(self, force_copy=False):
        max_id, max_arr = get_baseline(self.db_path, force_copy=force_copy)
        self.last_id = max_id
        self.last_arrival = max_arr
        self.primed = True
        self.logger("已建立增量基线 maxId={} maxArrival={}（不重放历史旧通知）".format(self.last_id, self.last_arrival))

    def _app_allowed(self, raw_pid):
        clean = clean_app_name(raw_pid)
        allow = self.nb.get("allow_apps") or []
        ignore = self.nb.get("ignore_apps") or []
        if _contains_any(raw_pid, ignore) or _contains_any(clean, ignore):
            return False
        if allow and not (_contains_any(raw_pid, allow) or _contains_any(clean, allow)):
            return False
        return True

    def _classify(self, title, body):
        text = "{} {}".format(title, body)
        if _contains_any(text, self.nb.get("alert_keywords") or []):
            return 1, 3
        if _contains_any(text, self.nb.get("ai_done_keywords") or []):
            try:
                dp = max(0, min(1, int(self.nb.get("default_priority", 0))))
            except Exception:
                dp = 0
            return dp, 1
        try:
            dp = max(0, min(1, int(self.nb.get("default_priority", 0))))
            dm = max(0, min(3, int(self.nb.get("default_melody", 0))))
        except Exception:
            dp, dm = 0, 0
        return dp, dm

    def _enqueue_retry(self, fields, now):
        """Store failed notification in bounded retry queue (newest 8, max 3 retries, stale dropped)."""
        for it in self.retry_queue:
            if it.get("fields") == fields:
                return
        self.retry_queue.append({"fields": dict(fields), "attempts": 0, "queued_at": now, "last_try": now})
        while len(self.retry_queue) > self.RETRY_MAX_ITEMS:
            self.retry_queue.pop(0)

    def _flush_retries(self, results, now):
        if self.dry_run or not self.retry_queue:
            return
        kept = []
        for it in list(self.retry_queue):
            age = now - float(it.get("queued_at", now))
            if age > self.RETRY_MAX_AGE_SEC:
                self.logger("离线重试队列丢弃过旧消息: {} | {}".format(
                    it["fields"].get("source"), it["fields"].get("title")))
                continue
            if int(it.get("attempts", 0)) >= self.RETRY_MAX_ATTEMPTS:
                self.logger("离线重试达上限(3次)丢弃: {} | {}".format(
                    it["fields"].get("source"), it["fields"].get("title")))
                continue
            fields = it["fields"]
            try:
                status, resp = self._post(fields)
                ok = 200 <= int(status) < 300
                if ok:
                    self.sent_count += 1
                    self.last_seen[(fields.get("title", ""), fields.get("body", ""))] = now
                    self.logger("离线重试成功 | {} | {} -> HTTP {} {}".format(
                        fields.get("source"), fields.get("title"), status, (resp or "")[:80]))
                    results.append({"id": None, "fields": fields, "status": status, "sent": True,
                                    "retry": True, "response": resp})
                    continue
            except Exception as e:
                self.logger("离线重试失败({}): {} | {}: {}".format(
                    int(it.get("attempts", 0)) + 1, fields.get("source"), fields.get("title"), e))
            it["attempts"] = int(it.get("attempts", 0)) + 1
            it["last_try"] = now
            if int(it["attempts"]) >= self.RETRY_MAX_ATTEMPTS:
                self.logger("离线重试达上限(3次)丢弃: {} | {}".format(
                    fields.get("source"), fields.get("title")))
                results.append({"id": None, "fields": fields, "status": None, "sent": False,
                                "retry": True, "error": "retry_limit"})
            else:
                kept.append(it)
        self.retry_queue = kept

    def poll_once(self, force_copy=False):
        # FW-COMP-03: config hot reload (also used by run loop)
        self.reload_config_if_changed()
        if not self.primed:
            self.prime(force_copy=force_copy)
            return []
        # FW-COMP-03: DB rebuild/compaction (MAX(Id) < last_id) -> reset baseline to current max
        try:
            cur_max_id, cur_max_arr = get_baseline(self.db_path, force_copy=force_copy)
            if cur_max_id < self.last_id:
                self.logger("检测到通知库重建/压缩 (MAX Id {} < last_id {})，自动复位 last_id".format(
                    cur_max_id, self.last_id))
                self.last_id = cur_max_id
                self.last_arrival = cur_max_arr
        except Exception:
            pass
        rows = fetch_notifications(self.db_path, since_id=self.last_id, force_copy=force_copy)
        results = []
        cooldown = float(self.nb.get("cooldown_sec", 3.0) or 0.0)
        now_prune = self.monotonic()
        # FW-COMP-03: prune expired cooldown keys to keep memory bounded
        if self.last_seen:
            for k in [k for k, ts in self.last_seen.items() if (now_prune - ts) > cooldown]:
                self.last_seen.pop(k, None)
        # FW-COMP-03: retry previously failed offline notifications first
        self._flush_retries(results, now_prune)
        for row in rows:
            self.last_id = max(self.last_id, row["id"])
            self.last_arrival = max(self.last_arrival, row["arrival"])
            raw_pid = row["primary_id"]
            if not self._app_allowed(raw_pid):
                continue
            texts = parse_payload_texts(row["payload"])
            if not texts:
                continue
            # FW-COMP-03: join multi <text> lines with " / " and clean control chars to spaces
            title = common.sanitize_notify_text(texts[0])
            body = " / ".join(common.sanitize_notify_text(t) for t in texts[1:]) if len(texts) > 1 else ""
            priority, melody = self._classify(title, body)
            fields = common.effective_notify_fields(clean_app_name(raw_pid), title, body, priority, melody)
            if not fields["title"] and not fields["body"]:
                continue
            now = self.monotonic()
            key = (fields["title"], fields["body"])
            prev = self.last_seen.get(key)
            if prev is not None and (now - prev) < cooldown:
                continue
            if self.dry_run:
                self.logger("[DRY-RUN] {} | {} | p={} m={} | {}".format(
                    fields["source"], fields["title"], fields["priority"], fields["melody"], fields["body"]))
                self.last_seen[key] = now
                self.sent_count += 1
                results.append({"id": row["id"], "fields": fields, "status": "dry-run", "sent": True,
                                "raw_primary": raw_pid})
                continue
            try:
                status, resp = self._post(fields)
                ok = 200 <= int(status) < 300
                if ok:
                    self.last_seen[key] = now
                    self.sent_count += 1
                else:
                    # HTTP non-2xx (device busy/offline) -> bounded retry buffer
                    self._enqueue_retry(fields, now)
                self.logger("推送 {} | {} | {} -> HTTP {} {}".format(
                    "OK" if ok else "FAIL/QUEUED", fields["source"], fields["title"],
                    status, (resp or "")[:80]))
                results.append({"id": row["id"], "fields": fields, "status": status, "sent": ok,
                                "raw_primary": raw_pid, "response": resp, "queued": not ok})
            except Exception as e:
                # FW-COMP-03: VFD offline -> keep notification in bounded retry queue (never silently drop)
                self._enqueue_retry(fields, now)
                self.logger("设备离线/推送异常（已入离线重试队列，不崩溃）: {}".format(e))
                results.append({"id": row["id"], "fields": fields, "status": None, "sent": False,
                                "raw_primary": raw_pid, "error": str(e), "queued": True})
        return results

    def run(self, stop_event=None):
        self.prime()
        interval = max(0.3, float(self.nb.get("poll_interval_sec", 1.0) or 1.0))
        self.logger("开始只读监听 {} | 轮询间隔 {:.1f}s | 冷却 {:.1f}s | dry_run={}".format(
            self.db_path, interval, float(self.nb.get("cooldown_sec", 3.0) or 0.0), self.dry_run))
        while True:
            if stop_event is not None and stop_event.is_set():
                break
            # FW-COMP-03: config mtime hot reload every cycle, even while disabled
            self.reload_config_if_changed()
            interval = max(0.3, float(self.nb.get("poll_interval_sec", 1.0) or 1.0))
            if not self.nb.get("enabled", True):
                if stop_event is not None:
                    stop_event.wait(1.0)
                else:
                    time.sleep(1.0)
                continue
            try:
                self.poll_once()
            except Exception as e:
                self.logger("读取通知库失败（只读快照安全兜底）: {}".format(e))
                if stop_event is not None:
                    stop_event.wait(2.0)
                else:
                    time.sleep(2.0)
                continue
            if stop_event is not None:
                stop_event.wait(interval)
            else:
                time.sleep(interval)


def main(argv=None):
    ap = argparse.ArgumentParser(description="GP1247AI Windows 通用通知只读监听")
    ap.add_argument("--config", default=None, help="config.json 路径（默认同目录 companion/config.json）")
    ap.add_argument("--list-apps", action="store_true", help="只读列出本机通知来源 App 与 5 条脱敏预览")
    ap.add_argument("--dry-run", action="store_true", help="仅终端打印，不向 VFD 发请求")
    ap.add_argument("--db", default=None, help="可选：指定 wpndatabase.db 路径（测试用）")
    args = ap.parse_args(argv)
    if args.list_apps:
        try:
            list_apps(args.db)
            return 0
        except Exception as e:
            common.log("notify", "读取通知来源失败: {}".format(e))
            return 1
    cfg_path = args.config if args.config else common.DEFAULT_CONFIG_PATH
    cfg = common.ensure_config(cfg_path, lambda m: common.log("notify", m))
    if not cfg.get("notify_bridge", {}).get("enabled", True):
        common.log("notify", "notify_bridge.enabled=false，监听处于待命（热重载可动态开启）")
    watcher = WinNotifyWatcher(config=cfg, config_path=cfg_path, db_path=args.db, dry_run=args.dry_run)
    try:
        watcher.run()
    except KeyboardInterrupt:
        common.log("notify", "收到退出信号，已安全停止")
    return 0


if __name__ == "__main__":
    sys.exit(main())
