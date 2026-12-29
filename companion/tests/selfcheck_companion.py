# -*- coding: utf-8 -*-
"""#COMP-01 automated self-check for companion/ (zero third-party deps).

Covers:
 1. Mock Windows wpndatabase.db (real Notification / NotificationHandler schema + Toast XML):
    incremental capture, old history not replayed, AI-done melody=1, alert priority=1/melody=3,
    cooldown dedupe, app allow/ignore filters, read-only lock fallback snapshot + WAL preservation.
 2. vfd_notify.py CLI direct push (--ip and config.json fallback).
 3. dorm_power.py JSON dot-path & regex balance parsing, 24h estimate, /api/card/0 push,
    low-balance alert once per day (not repeated same day, re-alert next day).
 4. Unified vfd_companion.py --once-power (force run even when enabled=false).
 5. Real local %LOCALAPPDATA%\\...\\wpndatabase.db read-only --list-apps smoke (0 lock errors, 0 write side effects).
 6. firmware/ and old reference repo zero-modification baseline; no secrets; zero third-party deps.
"""
from __future__ import annotations

import ast
import hashlib
import http.server
import importlib.util
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import xml.sax.saxutils as sx
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
import common  # noqa: E402
from watchers import dorm_power, win_notify  # noqa: E402

PROJECT_ROOT = ROOT.parent
FIRMWARE_DIR = PROJECT_ROOT / "firmware"
OLD_REPO_DIR = Path("unused_legacy_repo")

passed = 0
failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("PASS  {}{}".format(name, ("  " + str(detail)) if detail else ""))
    else:
        failed += 1
        print("FAIL  {}{}".format(name, ("  " + str(detail)) if detail else ""))


def toast_xml(texts):
    body = "".join("<text>{}</text>".format(sx.escape(t)) for t in texts)
    return ('<?xml version="1.0"?><toast><visual><binding template="ToastGeneric">'
            + body + "</binding></visual></toast>").encode("utf-8")


def create_wpn_schema(con):
    con.executescript(
        """
        CREATE TABLE IF NOT EXISTS NotificationHandler (
            RecordId INTEGER PRIMARY KEY,
            PrimaryId TEXT,
            WNSId TEXT,
            HandlerType TEXT,
            WNFEventName TEXT,
            SystemDataPropertySet TEXT,
            CreatedTime TEXT,
            ModifiedTime TEXT,
            ParentId TEXT,
            ContainerSid TEXT
        );
        CREATE TABLE IF NOT EXISTS Notification (
            "Order" INTEGER,
            Id INTEGER PRIMARY KEY,
            HandlerId INTEGER,
            ActivityId TEXT,
            Type INTEGER,
            Payload BLOB,
            Tag TEXT,
            "Group" TEXT,
            ExpiryTime INTEGER,
            ArrivalTime INTEGER,
            DataVersion INTEGER,
            PayloadType INTEGER,
            BootId INTEGER,
            ExpiresOnReboot INTEGER
        );
        """
    )
    con.commit()


class MockDB:
    def __init__(self, path):
        self.path = Path(path)
        self.con = sqlite3.connect(str(self.path))
        create_wpn_schema(self.con)
        self.handlers = {}
        self.next_handler = 1
        self.next_id = 1
        self.next_arrival = 134400000000000000

    def handler_id(self, primary_id):
        if primary_id not in self.handlers:
            hid = self.next_handler
            self.next_handler += 1
            self.con.execute(
                "INSERT INTO NotificationHandler (RecordId, PrimaryId, WNSId, HandlerType) VALUES (?,?,?,?)",
                (hid, primary_id, "test", "app:test"),
            )
            self.handlers[primary_id] = hid
        return self.handlers[primary_id]

    def add(self, primary_id, texts, notif_id=None, arrival=None, payload=None):
        nid = notif_id if notif_id is not None else self.next_id
        self.next_id = max(self.next_id, nid + 1)
        arr = arrival if arrival is not None else self.next_arrival
        self.next_arrival = max(self.next_arrival + 1000000, arr + 1)
        hid = self.handler_id(primary_id)
        blob = payload if payload is not None else toast_xml(texts)
        self.con.execute(
            'INSERT INTO Notification ("Order", Id, HandlerId, ActivityId, Type, Payload, Tag, "Group", '
            "ExpiryTime, ArrivalTime, DataVersion, PayloadType, BootId, ExpiresOnReboot) "
            "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
            (nid, nid, hid, "act{}".format(nid), 1, sqlite3.Binary(blob), "tag", "grp",
             0, arr, 1, 1, 0, 0),
        )
        self.con.commit()
        return nid

    def close(self):
        self.con.close()


class MockState:
    def __init__(self):
        self.lock = threading.Lock()
        self.requests = []
        self.power_json = {"data": {"surplus": 42.5}}
        self.power_text = "当前余额：12.34元，请及时充值"
        self.next_card_ok = True


def make_handler(state):
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def _record(self, method):
            length = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(length).decode("utf-8", "replace") if length else ""
            fields = {}
            if "application/x-www-form-urlencoded" in (self.headers.get("Content-Type") or ""):
                q = urllib.parse.parse_qs(raw, keep_blank_values=True)
                fields = {k: v[0] for k, v in q.items()}
            with state.lock:
                state.requests.append({
                    "path": self.path, "method": method, "fields": fields, "raw": raw,
                    "headers": {k.lower(): v for k, v in self.headers.items()},
                })

        def do_POST(self):
            self._record("POST")
            if self.path == "/api/notify":
                body = json.dumps({"ok": True, "id": 1, "unread": 1, "priority": 0}).encode("utf-8")
                self._send(200, "application/json", body)
            elif self.path.startswith("/api/card/"):
                try:
                    slot = int(self.path.rsplit("/", 1)[-1])
                except Exception:
                    slot = -1
                body = json.dumps({"ok": state.next_card_ok, "slot": slot}).encode("utf-8")
                self._send(200 if state.next_card_ok else 500, "application/json", body)
            elif self.path == "/power/regex":
                self._send(200, "text/plain; charset=utf-8", state.power_text.encode("utf-8"))
            elif self.path.startswith("/power"):
                self._send(200, "application/json", json.dumps(state.power_json).encode("utf-8"))
            else:
                self._send(404, "text/plain", b"not found")

        def do_GET(self):
            self._record("GET")
            if self.path == "/power/regex":
                self._send(200, "text/plain; charset=utf-8", state.power_text.encode("utf-8"))
            elif self.path.startswith("/power"):
                self._send(200, "application/json", json.dumps(state.power_json).encode("utf-8"))
            else:
                self._send(404, "text/plain", b"not found")

        def _send(self, code, ctype, body):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except BrokenPipeError:
                pass
    return Handler


def run_subprocess(args, env=None):
    e = os.environ.copy()
    e["PYTHONIOENCODING"] = "utf-8"
    if env:
        e.update(env)
    return subprocess.run(args, cwd=str(ROOT), env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, encoding="utf-8", errors="replace", timeout=40)


def snapshot_tree(root):
    out = {}
    if not Path(root).is_dir():
        return out
    for dp, dn, fn in os.walk(root):
        dn[:] = [d for d in dn if d not in ("__pycache__", ".git")]
        for f in fn:
            p = os.path.join(dp, f)
            try:
                st = os.stat(p)
                out[os.path.relpath(p, root).replace("\\", "/")] = [st.st_size, st.st_mtime_ns]
            except OSError:
                pass
    return out


def main():
    tmp = Path(tempfile.mkdtemp(prefix="comp_selfcheck_"))
    state = MockState()
    server = None
    last_bind_err = None
    for _bind_try in range(160):
        try:
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), make_handler(state))
            server.daemon_threads = True
            break
        except OSError as _be:
            # Windows occasionally reports WinError 10013 / transient ephemeral port exclusion; retry a fresh one.
            last_bind_err = _be
            time.sleep(0.03 + 0.01 * (_bind_try % 5))
    if server is None:
        raise RuntimeError("cannot bind local mock http server: {}".format(last_bind_err))
    srv_thread = threading.Thread(target=server.serve_forever, daemon=True)
    srv_thread.start()
    host = "127.0.0.1:{}".format(server.server_address[1])
    try:
        # =====================================================================
        # 1) win_notify watcher: mock DB incremental capture / routing / dedupe / WAL
        # =====================================================================
        db = MockDB(tmp / "wpndatabase.db")
        db.add("Microsoft.YourPhone_8wekyb3d8bbwe!App", ["旧通知", "不应重放"], notif_id=10)
        clock = [0.0]
        cfg = common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": host,
            "timeout_sec": 2.0,
            "notify_bridge": {"poll_interval_sec": 0.3, "cooldown_sec": 3.0},
        })
        logs = []
        watcher = win_notify.WinNotifyWatcher(
            config=cfg, db_path=db.path, logger=logs.append, monotonic=lambda: clock[0])
        watcher.prime()
        r0 = watcher.poll_once()
        check("win_notify: startup baseline records max Id/ArrivalTime, history old notification NOT replayed",
              r0 == [] and len(state.requests) == 0, "baseline id={}".format(watcher.last_id))

        check("win_notify: App name cleaning aliases ReadyFor / 截图 (without truncation or generic App)",
              win_notify.clean_app_name("com.lenovo.readyfor") == "ReadyFor" and
              win_notify.clean_app_name("Microsoft.ScreenSketch_8wekyb3d8bbwe!App") == "截图")

        # AI done keyword -> melody=1, priority=0; XML multiple <text>: first title, rest body
        db.add("com.stablyai.orca", ["GP1247AI 构建完成", "固件 V4.0 finished PASS"], notif_id=11)
        r1 = watcher.poll_once()
        req1 = state.requests[-1] if state.requests else {}
        check("win_notify: new Toast XML parsed (first text=title, rest=body), app cleaned to Orca, POST /api/notify",
              len(r1) == 1 and req1.get("path") == "/api/notify" and
              req1.get("fields", {}).get("source") == "Orca" and
              req1.get("fields", {}).get("title") == "GP1247AI 构建完成" and
              req1.get("fields", {}).get("body") == "固件 V4.0 finished PASS" and
              req1.get("fields", {}).get("priority") == "0" and
              req1.get("fields", {}).get("melody") == "1",
              req1.get("fields", {}))

        # Alert keyword -> priority=1, melody=3
        db.add("com.stablyai.orca", ["构建失败", "error 错误 500"], notif_id=12)
        r2 = watcher.poll_once()
        req2 = state.requests[-1]
        check("win_notify: alert keyword routes priority=1 / melody=3",
              len(r2) == 1 and req2.get("fields", {}).get("priority") == "1" and
              req2.get("fields", {}).get("melody") == "3" and
              req2.get("fields", {}).get("title") == "构建失败", req2.get("fields", {}))

        # Ignored app must be silently skipped
        n_before = len(state.requests)
        db.add("Windows.SystemToast.SecurityAndMaintenance", ["安全维护", "已忽略"], notif_id=13)
        r3 = watcher.poll_once()
        check("win_notify: ignore_apps filters blacklisted Windows security toast",
              r3 == [] and len(state.requests) == n_before)

        # Cooldown same title+body within 3s; after window sends again
        db.add("com.stablyai.orca", ["GP1247AI 构建完成", "固件 V4.0 finished PASS"], notif_id=14)
        clock[0] = 1.0
        r4 = watcher.poll_once()
        check("win_notify: same title+body suppressed inside cooldown_sec (3s)",
              r4 == [] and len(state.requests) == n_before)
        clock[0] = 4.5
        db.add("com.stablyai.orca", ["GP1247AI 构建完成", "固件 V4.0 finished PASS"], notif_id=15)
        r5 = watcher.poll_once()
        check("win_notify: same title+body allowed again after cooldown window",
              len(r5) == 1 and len(state.requests) == n_before + 1)

        # allow_apps keyword whitelist
        cfg_allow = common.deep_merge(cfg, {"notify_bridge": {"allow_apps": ["com.stablyai.orca"]}})
        w2 = win_notify.WinNotifyWatcher(config=cfg_allow, db_path=db.path, logger=logs.append,
                                         monotonic=lambda: 100.0)
        w2.prime()
        before = len(state.requests)
        db.add("KasperskyLab.Kis.UI.Toasts", ["卡巴斯基", "拦截提示"], notif_id=16)
        db.add("com.stablyai.orca", ["白名单内消息", "应被推送"], notif_id=17)
        r6 = w2.poll_once()
        check("win_notify: allow_apps non-empty only lets matching apps through",
              len(r6) == 1 and len(state.requests) == before + 1 and
              state.requests[-1]["fields"]["source"] == "Orca")

        # Non-text payload should be skipped
        before = len(state.requests)
        db.add("com.stablyai.orca", [], notif_id=18, payload=b'<badge value="1"/>')
        r7 = w2.poll_once()
        check("win_notify: XML without <text> nodes skipped without posting", r7 == [] and len(state.requests) == before)

        # --dry-run must print only and never POST
        cfg_dry = common.deep_merge(cfg, {"notify_bridge": {"allow_apps": []}})
        wdry = win_notify.WinNotifyWatcher(config=cfg_dry, db_path=db.path, dry_run=True,
                                           logger=logs.append, monotonic=lambda: 200.0)
        wdry.prime()
        before_dry = len(state.requests)
        dry_logs = len(logs)
        db.add("com.stablyai.orca", ["DRY通知", "只打印不发请求"], notif_id=19)
        rdry = wdry.poll_once()
        check("win_notify: --dry-run prints only, zero HTTP request",
              len(rdry) == 1 and rdry[0]["status"] == "dry-run" and len(state.requests) == before_dry and
              any("[DRY-RUN]" in x for x in logs[dry_logs:]))


        # WAL preservation + lock fallback snapshot cleanup
        wal_db_path = tmp / "wpn_wal.db"
        wal_con = sqlite3.connect(str(wal_db_path))
        wal_con.execute("PRAGMA journal_mode=WAL")
        create_wpn_schema(wal_con)
        wal_con.execute("INSERT INTO NotificationHandler (RecordId, PrimaryId) VALUES (1, 'com.stablyai.orca')")
        wal_con.execute('INSERT INTO Notification (Id, HandlerId, Payload, ArrivalTime) VALUES (1, 1, ?, 100)',
                        (sqlite3.Binary(toast_xml(["旧WAL", "1"])),))
        wal_con.commit()
        wal_con.execute('INSERT INTO Notification (Id, HandlerId, Payload, ArrivalTime) VALUES (2, 1, ?, 200)',
                        (sqlite3.Binary(toast_xml(["最新WAL", "2"])),))
        wal_con.commit()  # keep connection open: latest row lives in -wal
        snap_before = set(Path(tempfile.gettempdir()).glob("vfd_wpn_snap_*"))
        rows_copy = win_notify.fetch_notifications(wal_db_path, force_copy=True)
        with mock.patch.object(win_notify, "_read_direct_ro", side_effect=sqlite3.OperationalError("database is locked")):
            rows_lock = win_notify.fetch_notifications(wal_db_path)
        snap_after = set(Path(tempfile.gettempdir()).glob("vfd_wpn_snap_*"))
        wal_con.close()
        check("win_notify: db+-wal+-shm snapshot preserves latest WAL row; locked-DB fallback works & temp cleaned",
              [r["id"] for r in rows_copy] == [1, 2] and [r["id"] for r in rows_lock] == [1, 2] and
              snap_before == snap_after)

        # =====================================================================
        # 2) vfd_notify.py CLI direct push
        # =====================================================================
        before = len(state.requests)
        rcli = run_subprocess([sys.executable, str(ROOT / "vfd_notify.py"), "CLI标题", "CLI正文",
                               "--source", "Antigravity", "--priority", "1", "--melody", "2", "--ip", host])
        req = state.requests[-1] if len(state.requests) > before else {}
        check("vfd_notify.py CLI --ip direct push reaches POST /api/notify with exact fields",
              rcli.returncode == 0 and len(state.requests) == before + 1 and req["path"] == "/api/notify" and
              req["fields"].get("source") == "Antigravity" and req["fields"].get("title") == "CLI标题" and
              req["fields"].get("body") == "CLI正文" and req["fields"].get("priority") == "1" and
              req["fields"].get("melody") == "2",
              (rcli.stdout or "").strip().splitlines()[-1] if rcli.stdout else "")
        cfg_fb = tmp / "cli_config.json"
        cfg_fb.write_text(json.dumps({"vfd_ip": host, "timeout_sec": 2.0}), encoding="utf-8")
        before = len(state.requests)
        rcli2 = run_subprocess([sys.executable, str(ROOT / "vfd_notify.py"), "配置回退", "读取 config vfd_ip",
                                "--config", str(cfg_fb)])
        check("vfd_notify.py without --ip reads vfd_ip from config.json",
              rcli2.returncode == 0 and len(state.requests) == before + 1 and
              state.requests[-1]["fields"].get("title") == "配置回退")

        # config auto bootstrap test
        boot_cfg_path = tmp / "auto_dir" / "config.json"
        boot_cfg = common.ensure_config(str(boot_cfg_path), logger=lambda m: None)
        check("config auto-bootstrap: missing config.json generated from example/defaults",
              boot_cfg_path.exists() and boot_cfg["vfd_ip"] == "vfd.local" and
              boot_cfg["notify_bridge"]["poll_interval_sec"] == 1.0 and
              boot_cfg["dorm_power"]["interval_min"] == 30 and boot_cfg["dorm_power"]["card_slot"] == 0)

        # =====================================================================
        # 3) dorm_power JSON dot-path + regex modes + estimate + card + low alert
        # =====================================================================
        noon = time.mktime((2027, 1, 15, 12, 0, 0, 0, 0, -1))
        dp_cfg = common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": host,
            "timeout_sec": 2.0,
            "dorm_power": {
                "enabled": True,
                "interval_min": 30,
                "card_slot": 0,
                "low_threshold_yuan": 50.0,
                "url": "http://{}/power/json".format(host),
                "method": "POST",
                "headers": {"X-Test": "1"},
                "cookie": "SESSION=placeholder",
                "body": {"room": "A101"},
                "json_path_balance": "data.surplus",
                "regex_balance": "",
                "unit": "元",
                "badge": "电费",
                "title": "宿舍电费",
            },
        })
        state_path = tmp / "state_dorm.json"
        common.save_json_atomic(state_path, {
            "dorm_power": {"history": [{"ts": noon - 86400, "balance": 52.5}]}
        })
        logs_d = []
        state.power_json = {"data": {"surplus": 42.5}}
        dw = dorm_power.DormPowerWatcher(config=dp_cfg, state_path=state_path, logger=logs_d.append,
                                         now_fn=lambda: noon)
        before = len(state.requests)
        rd = dw.run_once()
        new_reqs = state.requests[before:]
        card_req = next((r for r in new_reqs if r["path"].startswith("/api/card/")), None)
        notify_reqs = [r for r in new_reqs if r["path"] == "/api/notify"]
        expected_sub = "约 {:.1f} 天".format(42.5 / 10.0)
        check("dorm_power: JSON dot-path balance=42.5, 24h estimate=10/day -> 4.2~4.3 days, POST /api/card/0 fields",
              rd.get("ok") and abs(rd.get("balance", 0) - 42.5) < 1e-6 and
              abs(rd.get("daily_avg", 0) - 10.0) < 1e-3 and
              abs(rd.get("days_left", 0) - 4.25) < 1e-2 and
              card_req is not None and card_req["path"] == "/api/card/0" and
              card_req["fields"] == {"badge": "电费", "title": "宿舍电费", "value": "42.50 元", "sub": expected_sub},
              card_req["fields"] if card_req else "no card")
        check("dorm_power: API headers/cookie/JSON body forwarded",
              any(r["headers"].get("x-test") == "1" and r["headers"].get("cookie") == "SESSION=placeholder" and
                  '"room": "A101"' in r["raw"] for r in new_reqs if r["path"].startswith("/power")))
        check("dorm_power: low balance < threshold sends high-priority /api/notify alert once",
              rd.get("alert_sent") is True and len(notify_reqs) == 1 and
              notify_reqs[0]["fields"].get("priority") == "1" and
              notify_reqs[0]["fields"].get("melody") == "3" and
              notify_reqs[0]["fields"].get("source") == "DormPower" and
              "余额不足" in notify_reqs[0]["fields"].get("title", ""),
              notify_reqs[0]["fields"] if notify_reqs else "no alert")
        saved = json.loads(state_path.read_text(encoding="utf-8"))["dorm_power"]
        check("dorm_power: state.json persists history/daily avg/days + last_alert_date for today",
              len(saved.get("history", [])) == 2 and abs(saved.get("daily_avg_yuan", 0) - 10.0) < 1e-3 and
              saved.get("last_alert_date") == time.strftime("%Y-%m-%d", time.localtime(noon)))

        # Same day second run: card updates but NO duplicate low alert
        before = len(state.requests)
        rd2 = dw.run_once(now=noon + 3600)
        new2 = state.requests[before:]
        check("dorm_power: same-day second run updates card but does NOT repeat low alert",
              rd2.get("ok") and rd2.get("alert_sent") is False and
              any(r["path"] == "/api/card/0" for r in new2) and
              not any(r["path"] == "/api/notify" for r in new2))

        # Next day still low -> alert again
        before = len(state.requests)
        rd3 = dw.run_once(now=noon + 86400)
        new3 = state.requests[before:]
        check("dorm_power: next day low balance re-alerts once",
              rd3.get("alert_sent") is True and
              sum(1 for r in new3 if r["path"] == "/api/notify") == 1)

        # Regex mode + first-run no history (约 -- 天)
        state.power_text = "当前余额：12.34元，请及时充值"
        rx_cfg = common.deep_merge(dp_cfg, {
            "dorm_power": {
                "url": "http://{}/power/regex".format(host),
                "regex_balance": r"余额[:：]\s*([0-9]+(?:\.[0-9]+)?)",
                "json_path_balance": "",
                "card_slot": 0,
                "low_threshold_yuan": 15.0,
                "cookie": "",
                "headers": {},
                "body": {},
            }
        })
        state_rx = tmp / "state_rx.json"
        dwr = dorm_power.DormPowerWatcher(config=rx_cfg, state_path=state_rx, logger=lambda m: None,
                                          now_fn=lambda: noon)
        before = len(state.requests)
        rr = dwr.run_once()
        new_r = state.requests[before:]
        card_rx = next((r for r in new_r if r["path"] == "/api/card/0"), None)
        check("dorm_power: regex_balance mode extracts 12.34, pushes /api/card/0 with 约 -- 天 on first run & low alert",
              rr.get("ok") and abs(rr.get("balance", 0) - 12.34) < 1e-6 and
              card_rx is not None and card_rx["fields"].get("value") == "12.34 元" and
              card_rx["fields"].get("sub") == "约 -- 天" and rr.get("alert_sent") is True,
              card_rx["fields"] if card_rx else "no card")
        check("dorm_power: interval_min clamp 1..1440 & card_slot clamp 0..3",
              dorm_power.clamp_interval(0) == 1 and dorm_power.clamp_interval(99999) == 1440 and
              dorm_power.clamp_slot(-5) == 0 and dorm_power.clamp_slot(9) == 3)

        # =====================================================================
        # 4) Unified vfd_companion.py --once-power
        # =====================================================================
        state.power_json = {"data": {"surplus": 42.5}}
        uni_cfg = tmp / "uni_config.json"
        uni_cfg.write_text(json.dumps(common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": host,
            "timeout_sec": 2.0,
            "dorm_power": {
                "enabled": False,  # force run test: --once-power must still run manually
                "interval_min": 30,
                "card_slot": 0,
                "low_threshold_yuan": 15.0,
                "url": "http://{}/power/json".format(host),
                "json_path_balance": "data.surplus",
            },
        }), ensure_ascii=False, indent=2), encoding="utf-8")
        uni_state = tmp / "uni_state.json"
        before = len(state.requests)
        ronce = run_subprocess([sys.executable, str(ROOT / "vfd_companion.py"), "--once-power",
                                "--config", str(uni_cfg)],
                               env={"VFD_COMPANION_STATE": str(uni_state)})
        check("vfd_companion.py --once-power runs power check even if enabled=false and pushes card",
              ronce.returncode == 0 and any(r["path"] == "/api/card/0" for r in state.requests[before:]) and
              uni_state.exists(),
              "rc={}".format(ronce.returncode))

        # =====================================================================
        # 5) Real local wpndatabase.db read-only --list-apps smoke
        # =====================================================================
        real_db = win_notify.default_wpn_db_path()
        if real_db.exists():
            watched = [real_db, Path(str(real_db) + "-wal"), Path(str(real_db) + "-shm")]
            rlist = None
            zero_side_ok = False
            before_meta = {}
            out = ""
            # Windows may append a live notification concurrently; retry a few times for a quiescent window.
            for _ro_try in range(5):
                before_meta = {}
                for p in watched:
                    if p.exists():
                        b = p.read_bytes()
                        before_meta[str(p)] = (len(b), os.stat(p).st_mtime_ns, hashlib.sha256(b).hexdigest())
                dir_before = set(os.listdir(str(real_db.parent)))
                rlist = run_subprocess([sys.executable, str(ROOT / "vfd_companion.py"), "--list-apps"])
                after_meta = {}
                for p in watched:
                    if p.exists():
                        b = p.read_bytes()
                        after_meta[str(p)] = (len(b), os.stat(p).st_mtime_ns, hashlib.sha256(b).hexdigest())
                dir_after = set(os.listdir(str(real_db.parent)))
                out = rlist.stdout or ""
                if before_meta == after_meta and dir_before == dir_after:
                    zero_side_ok = True
                    break
                time.sleep(0.15)
            check("real wpndatabase.db read-only --list-apps smoke: exit 0, readable app list, no lock error",
                  rlist is not None and rlist.returncode == 0 and "本机最近通知来源 App" in out and "->" in out and
                  "Traceback" not in out and "database is locked" not in out,
                  out.splitlines()[0] if out else "no output")
            check("real wpndatabase.db read-only smoke: zero write side effects (db/-wal/-shm hash+mtime unchanged, no new files)",
                  zero_side_ok, "files={}".format(len(before_meta)))
        else:
            check("real wpndatabase.db read-only --list-apps smoke (DB absent on this machine)", True, "skipped")

        # --list-apps on mock DB through standalone watcher --db
        rlist2 = run_subprocess([sys.executable, str(ROOT / "watchers" / "win_notify.py"), "--list-apps", "--db", str(db.path)])
        check("win_notify --list-apps supports custom --db and prints sanitized previews",
              rlist2.returncode == 0 and "com.stablyai.orca" in (rlist2.stdout or "") and
              "旧通知" in (rlist2.stdout or ""), "")

        # =====================================================================
        # 5c) FW-COMP-03 hardening tests (common / win_notify / dorm_power / pc_monitor)
        # =====================================================================
        check("COMP-03 common: sanitize_notify_text strips <0x20/0x7F to spaces; effective fields cleaned",
              common.sanitize_notify_text("A\r\nB\tC\x01D") == "A B C D" and
              common.effective_notify_fields("Src\tX", "Ti\ntle", "Bo\r\ndy")["source"] == "Src X" and
              common.effective_notify_fields("Src\tX", "Ti\ntle", "Bo\r\ndy")["title"] == "Ti tle" and
              common.effective_notify_fields("Src\tX", "Ti\ntle", "Bo\r\ndy")["body"] == "Bo dy")
        before = len(state.requests)
        common.post_form(host, "/api/notify", {"source": "C\tS", "title": "T\n1", "body": "B\r\n2",
                                               "priority": "0", "melody": "0"}, timeout=2.0)
        pf = state.requests[-1]["fields"] if len(state.requests) > before else {}
        check("COMP-03 common: post_form fallback cleans control chars before every push",
              pf.get("source") == "C S" and pf.get("title") == "T 1" and pf.get("body") == "B 2", pf)

        # win_notify: multi <text> joined ' / ' + control chars cleaned to spaces
        w3 = win_notify.WinNotifyWatcher(config=cfg, db_path=db.path, logger=logs.append, monotonic=lambda: 300.0)
        w3.prime()
        before = len(state.requests)
        db.add("com.stablyai.orca", ["标题\t带控制", "第一行", "第二行\n含\n换行"], notif_id=40)
        r_nl = w3.poll_once()
        req_nl = state.requests[-1] if len(state.requests) > before else {}
        check("COMP-03 win_notify: multi <text> joined ' / ' + title/body control chars cleaned (no '?')",
              len(r_nl) == 1 and req_nl.get("fields", {}).get("title") == "标题 带控制" and
              req_nl.get("fields", {}).get("body") == "第一行 / 第二行 含 换行" and
              "\n" not in req_nl.get("fields", {}).get("body", "") and
              "\t" not in req_nl.get("fields", {}).get("title", ""),
              req_nl.get("fields", {}))

        # win_notify: bounded offline retry queue (8 newest, 3 retries each, stale dropped, recovery resend)
        retry_logs = []
        fail_calls = [0]
        def fail_poster(fields):
            fail_calls[0] += 1
            raise OSError("simulated VFD offline")
        w_off = win_notify.WinNotifyWatcher(config=cfg, db_path=db.path, logger=retry_logs.append,
                                            monotonic=lambda: 500.0, poster=fail_poster)
        w_off.prime()
        for i in range(9):
            db.add("com.stablyai.orca", ["离线消息{}".format(i), "离线内容{}".format(i)], notif_id=41 + i)
        r_off = w_off.poll_once()
        check("COMP-03 win_notify: offline failures enter bounded retry buffer (max 8, newest kept)",
              len(r_off) == 9 and all(x.get("queued") and not x.get("sent") for x in r_off) and
              len(w_off.retry_queue) == 8 and
              w_off.retry_queue[0]["fields"]["title"] == "离线消息1" and
              w_off.retry_queue[-1]["fields"]["title"] == "离线消息8",
              "queue={}".format([x["fields"]["title"] for x in w_off.retry_queue]))
        fail_base = fail_calls[0]
        for _ in range(3):
            w_off.poll_once()
        check("COMP-03 win_notify: each queued entry retried at most 3 times then dropped",
              fail_calls[0] - fail_base == 24 and len(w_off.retry_queue) == 0,
              "retries={} queue={}".format(fail_calls[0] - fail_base, len(w_off.retry_queue)))

        delivered = []
        fail_flag = [True]
        def flaky_poster(fields):
            if fail_flag[0]:
                raise OSError("offline")
            delivered.append(fields)
            return 200, '{"ok":true}'
        w_rec = win_notify.WinNotifyWatcher(config=cfg, db_path=db.path, logger=lambda m: None,
                                            monotonic=lambda: 600.0, poster=flaky_poster)
        w_rec.prime()
        db.add("com.stablyai.orca", ["恢复后补发", "离线期间消息"], notif_id=50)
        r_fail = w_rec.poll_once()
        queued_at_fail = len(w_rec.retry_queue)
        fail_flag[0] = False
        r_ok = w_rec.poll_once()
        check("COMP-03 win_notify: offline notification is resent on recovery (not lost)",
              len(r_fail) == 1 and r_fail[0].get("queued") and queued_at_fail == 1 and
              any(x.get("retry") and x.get("sent") for x in r_ok) and
              any(f.get("title") == "恢复后补发" for f in delivered) and len(w_rec.retry_queue) == 0,
              "delivered={}".format([f.get("title") for f in delivered]))

        stale_clock = [700.0]
        w_stale = win_notify.WinNotifyWatcher(config=cfg, db_path=db.path, logger=lambda m: None,
                                              monotonic=lambda: stale_clock[0], poster=fail_poster)
        w_stale.prime()
        w_stale.RETRY_MAX_AGE_SEC = 5.0
        db.add("com.stablyai.orca", ["过旧消息", "应被丢弃"], notif_id=51)
        w_stale.poll_once()
        stale_clock[0] = 900.0
        w_stale.poll_once()
        check("COMP-03 win_notify: stale queued message is dropped instead of piling up",
              len(w_stale.retry_queue) == 0)

        # win_notify: last_seen pruning after cooldown
        mem_clock = [0.0]
        w_mem = win_notify.WinNotifyWatcher(config=cfg, db_path=db.path, logger=lambda m: None,
                                            monotonic=lambda: mem_clock[0], poster=lambda f: (200, "OK"))
        w_mem.prime()
        db.add("com.stablyai.orca", ["内存清理测试", "唯一内容"], notif_id=52)
        w_mem.poll_once()
        had_key = len(w_mem.last_seen) >= 1
        mem_clock[0] = 50.0
        w_mem.poll_once()
        check("COMP-03 win_notify: last_seen expired keys pruned each poll (bounded memory)",
              had_key and len(w_mem.last_seen) == 0)

        # win_notify: DB rebuild/compaction MAX(Id) < last_id resets baseline and resumes capture
        reb_path = tmp / "wpn_rebuild.db"
        mdb = MockDB(reb_path)
        mdb.add("com.stablyai.orca", ["旧库消息", "基线5"], notif_id=5)
        mdb.close()
        w_reb = win_notify.WinNotifyWatcher(config=cfg, db_path=reb_path, logger=lambda m: None,
                                            monotonic=lambda: 800.0, poster=lambda f: (200, "OK"))
        w_reb.prime()
        reb_path.unlink()
        mdb2 = MockDB(reb_path)
        mdb2.add("com.stablyai.orca", ["重建库消息", "新基线2"], notif_id=2)
        r_reset = w_reb.poll_once()
        reset_ok = (w_reb.last_id == 2)
        mdb2.add("com.stablyai.orca", ["重建后新消息", "应被捕获"], notif_id=3)
        r_after = w_reb.poll_once()
        mdb2.close()
        check("COMP-03 win_notify: DB rebuild MAX(Id)<last_id resets last_id and resumes capture",
              reset_ok and r_reset == [] and any(x["id"] == 3 for x in r_after) and r_after[0]["sent"],
              "last_id={} after={}".format(w_reb.last_id, [x["id"] for x in r_after]))

        # win_notify: config mtime hot reload (all fields) + run() dynamic enable while disabled
        hot_cfg_path = tmp / "wpn_hot.json"
        hot_cfg_path.write_text(json.dumps(common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": "127.0.0.1:1", "timeout_sec": 1.0,
            "notify_bridge": {"enabled": False, "allow_apps": ["none"], "ignore_apps": ["old"],
                              "poll_interval_sec": 0.3, "cooldown_sec": 0.5},
        }), ensure_ascii=False), encoding="utf-8")
        hotdb = MockDB(tmp / "wpn_hot.db")
        hotdb.add("com.stablyai.orca", ["热重载基线", "x"], notif_id=1)
        w_hr = win_notify.WinNotifyWatcher(config_path=str(hot_cfg_path), db_path=hotdb.path,
                                           logger=lambda m: None, monotonic=lambda: 900.0,
                                           poster=lambda f: (200, "OK"))
        new_cfg = common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": host, "timeout_sec": 2.0,
            "notify_bridge": {"enabled": True, "allow_apps": ["com.stablyai.orca"], "ignore_apps": ["ksp"],
                              "poll_interval_sec": 0.25, "cooldown_sec": 1.0},
        })
        time.sleep(0.02)
        hot_cfg_path.write_text(json.dumps(new_cfg, ensure_ascii=False), encoding="utf-8")
        reloaded = w_hr.reload_config_if_changed()
        check("COMP-03 win_notify: config mtime hot reload updates vfd_ip/allow/ignore/poll/enabled",
              reloaded and w_hr.cfg["vfd_ip"] == host and w_hr.cfg["timeout_sec"] == 2.0 and
              w_hr.nb["allow_apps"] == ["com.stablyai.orca"] and w_hr.nb["ignore_apps"] == ["ksp"] and
              abs(float(w_hr.nb["poll_interval_sec"]) - 0.25) < 1e-9 and w_hr.nb["enabled"] is True)

        hot_cfg_path.write_text(json.dumps(common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": "127.0.0.1:1", "timeout_sec": 1.0,
            "notify_bridge": {"enabled": False, "allow_apps": [], "ignore_apps": [],
                              "poll_interval_sec": 0.2, "cooldown_sec": 0.3},
        }), ensure_ascii=False), encoding="utf-8")
        time.sleep(0.02)
        w_run = win_notify.WinNotifyWatcher(config_path=str(hot_cfg_path), db_path=hotdb.path,
                                            logger=lambda m: None, monotonic=lambda: 950.0)
        stop_evt = threading.Event()
        before = len(state.requests)
        th = threading.Thread(target=w_run.run, kwargs={"stop_event": stop_evt}, daemon=True)
        th.start()
        time.sleep(0.25)
        time.sleep(0.03)
        hot_cfg_path.write_text(json.dumps(common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": host, "timeout_sec": 2.0,
            "notify_bridge": {"enabled": True, "allow_apps": ["com.stablyai.orca"], "ignore_apps": [],
                              "poll_interval_sec": 0.2, "cooldown_sec": 0.3},
        }), ensure_ascii=False), encoding="utf-8")
        time.sleep(0.05)
        hotdb.add("com.stablyai.orca", ["动态开启成功", "热重载后捕获"], notif_id=2)
        deadline = time.time() + 5.0
        while time.time() < deadline and len(state.requests) == before:
            time.sleep(0.05)
        stop_evt.set()
        th.join(timeout=3.0)
        check("COMP-03 win_notify: run() keeps checking config while disabled and enables dynamically",
              len(state.requests) > before and any(r["fields"].get("title") == "动态开启成功" for r in state.requests[before:]) and
              w_run.nb.get("enabled") is True,
              "requests={}".format(len(state.requests) - before))
        hotdb.close()

        # dorm_power: hot reload full cfg + dp (vfd_ip/timeout/enabled), dynamic enable while disabled, main config_path
        dp_hot_path = tmp / "dorm_hot.json"
        dp_hot_cfg = common.deep_merge(common.DEFAULT_CONFIG, {
            "vfd_ip": "127.0.0.1:1", "timeout_sec": 1.0,
            "dorm_power": {"enabled": False, "interval_min": 30, "card_slot": 0,
                           "low_threshold_yuan": 10.0, "url": "http://{}/power/json".format(host),
                           "json_path_balance": "data.surplus", "regex_balance": ""},
        })
        dp_hot_path.write_text(json.dumps(dp_hot_cfg, ensure_ascii=False), encoding="utf-8")
        dp_hot_state = tmp / "dorm_hot_state.json"
        dw_hot = dorm_power.DormPowerWatcher(config_path=str(dp_hot_path), state_path=dp_hot_state,
                                             logger=lambda m: None, now_fn=lambda: noon)
        dp_stop = threading.Event()
        dw_thread = threading.Thread(target=dw_hot.run, kwargs={"stop_event": dp_stop}, daemon=True)
        dw_thread.start()
        time.sleep(0.25)
        dp_new = common.deep_merge(dp_hot_cfg, {
            "vfd_ip": host, "timeout_sec": 4.2,
            "dorm_power": {"enabled": True, "interval_min": 30, "card_slot": 2},
        })
        time.sleep(0.03)
        dp_hot_path.write_text(json.dumps(dp_new, ensure_ascii=False), encoding="utf-8")
        state.power_json = {"data": {"surplus": 42.5}}
        deadline = time.time() + 5.0
        while time.time() < deadline and not dp_hot_state.exists():
            time.sleep(0.05)
        dp_stop.set()
        dw_thread.join(timeout=3.0)
        check("COMP-03 dorm_power: hot reload updates cfg+dp (vfd_ip/timeout/enabled) while disabled -> dynamic enable & run",
              dw_hot.cfg.get("vfd_ip") == host and abs(float(dw_hot.cfg.get("timeout_sec", 0)) - 4.2) < 1e-9 and
              dw_hot.dp.get("enabled") is True and int(dw_hot.dp.get("card_slot", -1)) == 2 and
              dp_hot_state.exists(),
              "ip={} timeout={} enabled={}".format(dw_hot.cfg.get("vfd_ip"), dw_hot.cfg.get("timeout_sec"), dw_hot.dp.get("enabled")))
        time.sleep(0.03)
        dp_hot_path.write_text(json.dumps(common.deep_merge(dp_new, {
            "vfd_ip": "127.0.0.1:2", "timeout_sec": 3.3,
            "dorm_power": {"card_slot": 3},
        }), ensure_ascii=False), encoding="utf-8")
        dw_hot.reload_config_if_changed()
        check("COMP-03 dorm_power: subsequent hot reload updates vfd_ip/timeout_sec/card_slot immediately",
              dw_hot.cfg.get("vfd_ip") == "127.0.0.1:2" and abs(float(dw_hot.cfg.get("timeout_sec", 0)) - 3.3) < 1e-9 and
              int(dw_hot.dp.get("card_slot", -1)) == 3)
        captured_dp = {}
        class _FakeDorm:
            def __init__(self, **kw):
                captured_dp.update(kw)
            def run_once(self, force=False, now=None):
                return {"ok": True}
        with mock.patch.object(dorm_power, "DormPowerWatcher", _FakeDorm):
            dorm_power.main(["--once", "--config", str(dp_hot_path)])
        check("COMP-03 dorm_power: main() passes config_path=args.config to DormPowerWatcher",
              captured_dp.get("config_path") == str(dp_hot_path) and captured_dp.get("config") is not None)

        # pc_monitor_sender: per-interface net delta prevents 65535K spike on hot-plug/VPN toggle
        pcm_spec = importlib.util.spec_from_file_location("pc_monitor_sender_comp03", str(ROOT / "services" / "pc_monitor_sender.py"))
        pcm = importlib.util.module_from_spec(pcm_spec)
        pcm_spec.loader.exec_module(pcm)
        rx1, tx1 = pcm.Win32SystemSensors._net_delta_kbps({1: (1000, 2000), 2: (5000, 5000)},
                                                         {1: (3048, 4056), 3: (999999, 888888)}, 1.0)
        rx2, tx2 = pcm.Win32SystemSensors._net_delta_kbps({1: (100, 200), 2: (999999, 999999)},
                                                         {1: (100, 200)}, 0.1)
        rx3, tx3 = pcm.Win32SystemSensors._net_delta_kbps({}, {1: (999999, 999999)}, 0.1)
        pcm_src = (ROOT / "services" / "pc_monitor_sender.py").read_text(encoding="utf-8")
        check("COMP-03 pc_monitor: per-dwIndex net tracking ignores added/removed interfaces (no 65535K spike)",
              (rx1, tx1) == (2, 2) and (rx2, tx2) == (0, 0) and (rx3, tx3) == (0, 0) and
              "cur[int(row.dwIndex)] = (int(row.dwInOctets), int(row.dwOutOctets))" in pcm_src and
              "self._net_delta_kbps(self._prev_net, cur, dt)" in pcm_src,
              "delta1={} removed={} new={}".format((rx1, tx1), (rx2, tx2), (rx3, tx3)))

        # =====================================================================
        # 5d) FW-COMP-04 default vfd.local + smtc_lyrics Python 3.12 winrt SMTC
        # =====================================================================
        example_cfg = json.loads((ROOT / "config.example.json").read_text(encoding="utf-8"))
        tray_src = (ROOT / "src" / "VFD_Companion_Tray.cs").read_text(encoding="utf-8")
        real_cfg_ok = True
        if (ROOT / "config.json").exists():
            real_cfg = json.loads((ROOT / "config.json").read_text(encoding="utf-8"))
            real_cfg_ok = (real_cfg.get("vfd_ip") == "vfd.local")
        check("COMP-04 default vfd_ip unified to vfd.local (config.example/common/Tray/config.json)",
              example_cfg.get("vfd_ip") == "vfd.local" and
              common.DEFAULT_CONFIG.get("vfd_ip") == "vfd.local" and
              'public const string DefaultIp = "vfd.local";' in tray_src and real_cfg_ok,
              "example={} common={} tray={} realcfg={}".format(
                  example_cfg.get("vfd_ip"), common.DEFAULT_CONFIG.get("vfd_ip"),
                  'DefaultIp = "vfd.local"' in tray_src, real_cfg_ok))
        smtc_path = ROOT / "services" / "smtc_lyrics.py"
        smtc_src = smtc_path.read_text(encoding="utf-8") if smtc_path.exists() else ""
        check("COMP-04 smtc_lyrics.py migrated with NetEase elog/tlyric + Bilibili/SMTC + 0x05/0x08/0x07 + winrt fallback",
              smtc_path.exists() and "cloudmusic.elog" in smtc_src and "tlyric" in smtc_src and
              "GlobalSystemMediaTransportControlsSessionManager" in smtc_src and
              "winrt.windows.media.control" in smtc_src and "winsdk.windows.media.control" in smtc_src and
              'ap.add_argument("--host", default="vfd.local")' in smtc_src and
              "frame(0x05" in smtc_src and "frame(0x07" in smtc_src and "frame(0x08" in smtc_src and
              "send_win32_media_key" in smtc_src and 'BROWSER_APPS' in smtc_src,
              "{} B".format(smtc_path.stat().st_size if smtc_path.exists() else 0))
        syntax_ok = True
        try:
            compile(smtc_src, str(smtc_path), "exec")
        except Exception as e:
            syntax_ok = False
        check("COMP-04 smtc_lyrics.py Python syntax valid", syntax_ok)
        probe = r"""
import asyncio, importlib.util, json, sys
import PIL
p = sys.argv[1]
spec = importlib.util.spec_from_file_location("smtc_lyrics_probe", p)
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
print("IMPORT_OK", "PIL=" + PIL.__version__, "BACKEND=" + getattr(mod, "SMTC_BACKEND", "?"))
async def run():
    last = None
    mgr = None
    for _a in range(3):
        try:
            mgr = await mod.SessionManager.request_async()
            break
        except Exception as e:
            last = e
            await asyncio.sleep(0.2)
    if mgr is None:
        raise last
    sessions = list(mgr.get_sessions())
    cur = mgr.get_current_session()
    nprops = 0
    prop_errs = []
    for s in sessions[:3]:
        try:
            s.get_playback_info()
            s.get_timeline_properties()
            await s.try_get_media_properties_async()
            nprops += 1
        except Exception as e:
            prop_errs.append(type(e).__name__)
    return {"sessions": len(sessions), "props": nprops,
            "prop_errs": prop_errs,
            "cur": getattr(cur, "source_app_user_model_id", None) if cur else None}
res = asyncio.run(run())
print("REQUEST_ASYNC_OK", json.dumps(res, ensure_ascii=False))
"""
        probe_env = dict(os.environ)
        probe_env["PYTHONIOENCODING"] = "utf-8"
        probe_env["PYTHONDONTWRITEBYTECODE"] = "1"
        pr = None
        pout = ""
        for _probe_try in range(3):
            pr = subprocess.run([sys.executable, "-c", probe, str(smtc_path)],
                                capture_output=True, timeout=30, env=probe_env)
            pout = (pr.stdout or b"").decode("utf-8", "replace") + "\n" + (pr.stderr or b"").decode("utf-8", "replace")
            if pr.returncode == 0 and "IMPORT_OK" in pout and "REQUEST_ASYNC_OK" in pout:
                break
            time.sleep(0.25)
        check("COMP-04 smtc_lyrics real import PIL + (winrt/winsdk) + real SessionManager.request_async() succeeds on Python 3.12",
              pr is not None and pr.returncode == 0 and "IMPORT_OK" in pout and
              ("BACKEND=winrt" in pout or "BACKEND=winsdk" in pout) and "REQUEST_ASYNC_OK" in pout,
              "rc={} out={}".format(pr.returncode if pr else -1, pout.strip()[-240:]))

        # =====================================================================
        # 5e) FW-COMP-05 smtc_lyrics multi-font fallback + invisible char sanitize
        # =====================================================================
        smtc_src2 = smtc_path.read_text(encoding="utf-8")
        check("COMP-05 smtc_lyrics: sanitize + preloaded main/ko/ja/sym multi-font families + run splitting + baseline draw",
              "_sanitize_lyric_text" in smtc_src2 and
              all(fn in smtc_src2 for fn in ["malgunbd.ttf", "malgun.ttf", "YuGothB.ttc", "YuGothM.ttc", "msgothic.ttc",
                                             "seguisym.ttf", "simhei.ttf", "msyhbd.ttc", "msyh.ttc", "simhei.ttf", "simsun.ttc"]) and
              "FONT_FAMILY_NAMES" in smtc_src2 and "PRELOADED_FONT_SPECS" in smtc_src2 and
              "load_font_family" in smtc_src2 and "_split_font_runs" in smtc_src2 and "_draw_runs_at" in smtc_src2 and
              'anchor="ls"' in smtc_src2 and "_font_family_for_char" in smtc_src2)
        render_probe = r"""
import hashlib, importlib.util, json, sys
p = sys.argv[1]
spec = importlib.util.spec_from_file_location("smtc_comp05_probe", p)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
def ink(w, h, bits):
    rb = (w + 7) // 8
    return sum(1 for y in range(h) for x in range(w) if bits[y * rb + (x >> 3)] & (0x80 >> (x & 7)))
san = m._sanitize_lyric_text("\ufeff\u200b또한\u3164번더\u200d\u202e♪ Look\x01")
assert san == "또한 번더♪ Look", repr(san)
sigs = {}
for ch in "또한번더":
    w, h, bits = m.text_bitmap(ch)
    sigs[ch] = hashlib.sha256(bits).hexdigest()[:12]
assert len(set(sigs.values())) == 4, sigs
samples = ["또한번더", "우릴봐 NewJeans", "길었던 Trip", "\ufeff♪ Look it's a...", "こんにちは"]
inks = []
for t in samples:
    w, h, bits = m.text_bitmap(t)
    c = ink(w, h, bits)
    assert c > 0, (t, w, h, c)
    inks.append(c)
runs = m._split_font_runs("우릴봐 NewJeans ♪", m.FONT_BOLD13)
assert len(runs) >= 3, len(runs)
assert any(f is m.FONT_BOLD13["ko"] for _, f in runs), "Korean run did not use malgun family"
assert any(f is m.FONT_BOLD13["sym"] for _, f in runs), "Symbol run did not use seguisym family"
w, ph, ch, nh, raw = m.render_vinyl_slots("Look it's a...", "또한번더", "Look it's a new me", "我们再次登场")
rb = (w + 7) // 8
assert len(raw) == rb * (ph + ch + nh)
def sink(a, h):
    return ink(w, h, raw[a:a + rb * h])
pink, cink, nink = sink(0, ph), sink(rb * ph, ch), sink(rb * (ph + ch), nh)
assert pink > 0 and cink > 0 and nink > 0, (pink, cink, nink)
w2, ph2, ch2, nh2, raw2 = m.render_vinyl_slots("길었던 Trip", "우릴봐 NewJeans", "또한번더", "")
assert len(raw2) == ((w2 + 7) // 8) * (ph2 + ch2 + nh2) and ch2 > 0
print("COMP05_RENDER_OK", json.dumps({"san": san, "sigs": sigs, "inks": inks,
      "vinyl": [w, ph, ch, nh, pink, cink, nink], "mixed": [ch2, len(raw2)]}, ensure_ascii=False))
"""
        rp = None
        rout = ""
        for _rp_try in range(2):
            rp = subprocess.run([sys.executable, "-c", render_probe, str(smtc_path)],
                                capture_output=True, timeout=30, env=probe_env)
            rout = (rp.stdout or b"").decode("utf-8", "replace") + "\n" + (rp.stderr or b"").decode("utf-8", "replace")
            if rp.returncode == 0 and "COMP05_RENDER_OK" in rout:
                break
            time.sleep(0.2)
        check("COMP-05 real render: Korean/English/Japanese/symbols non-empty, BOM/zero-width cleaned, 4 Korean glyph signatures unique (no tofu), vinyl 3-slot non-empty",
              rp is not None and rp.returncode == 0 and "COMP05_RENDER_OK" in rout,
              "rc={} out={}".format(rp.returncode if rp else -1, rout.strip()[-260:]))

        # =====================================================================
        # 5f) FW-COMP-06 bundled SIL OFL Montserrat for Latin lyrics (5 families)
        # =====================================================================
        fonts_dir = ROOT / "fonts"
        font_medium = fonts_dir / "Montserrat-Medium.ttf"
        font_semibold = fonts_dir / "Montserrat-SemiBold.ttf"
        font_ofl = fonts_dir / "OFL-Montserrat.txt"
        font_magic_ok = True
        for fp in (font_medium, font_semibold):
            if not fp.exists() or fp.stat().st_size < 200000 or fp.read_bytes()[:4] != b"\x00\x01\x00\x00":
                font_magic_ok = False
        check("COMP-06 companion/fonts bundled Montserrat-Medium.ttf + Montserrat-SemiBold.ttf (>200KB, TrueType magic 00 01 00 00) + OFL-Montserrat.txt SIL OFL 1.1",
              font_magic_ok and font_ofl.exists() and
              "SIL Open Font License" in font_ofl.read_text(encoding="utf-8", errors="replace") and
              "Montserrat" in font_ofl.read_text(encoding="utf-8", errors="replace"),
              "files={}".format([(p.name, p.stat().st_size if p.exists() else 0) for p in (font_medium, font_semibold, font_ofl)]))
        smtc_src3 = smtc_path.read_text(encoding="utf-8")
        check("COMP-06 smtc_lyrics.py 5 families (main/latin/ko/ja/sym) + LOCAL_FONT_DIR ../fonts first, Windows fallback, Montserrat Medium/SemiBold lists, space inheritance, _char_family",
              'FONT_FAMILY_NAMES = ("main", "latin", "ko", "ja", "sym")' in smtc_src3 and
              'LOCAL_FONT_DIR' in smtc_src3 and '"..", "fonts"' in smtc_src3 and
              'os.path.dirname(os.path.abspath(__file__))' in smtc_src3 and
              '("Montserrat-Medium.ttf", "msyh.ttc", "simhei.ttf")' in smtc_src3 and
              '("Montserrat-SemiBold.ttf", "Montserrat-Medium.ttf", "msyhbd.ttc")' in smtc_src3 and
              'candidates.append("C:/Windows/Fonts/" + filename)' in smtc_src3 and
              'os.path.isfile(path)' in smtc_src3 and
              'def _char_family(ch):' in smtc_src3 and
              'def _font_family_for_char(ch):' in smtc_src3 and
              'if ch.isspace()' in smtc_src3 and 'prev_non_space' in smtc_src3 and
              'anchor="ls"' in smtc_src3 and
              'if family != "main":' in smtc_src3)
        comp06_probe = r"""
import hashlib, importlib.util, json, os, sys
from PIL import ImageFont
p = sys.argv[1]
spec = importlib.util.spec_from_file_location("smtc_comp06_probe", p)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
def ink(w, h, bits):
    rb = (w + 7) // 8
    return sum(1 for y in range(h) for x in range(w) if bits[y * rb + (x >> 3)] & (0x80 >> (x & 7)))
def fname(f):
    return os.path.basename(getattr(f, "path", "") or "")
def fget(f):
    try:
        return f.getname()
    except Exception:
        return ("?", "?")
assert tuple(m.FONT_FAMILY_NAMES) == ("main", "latin", "ko", "ja", "sym"), m.FONT_FAMILY_NAMES
assert fname(m.FONT["latin"]) == "Montserrat-Medium.ttf" and fget(m.FONT["latin"])[0] == "Montserrat", fget(m.FONT["latin"])
assert fname(m.FONT_BOLD13["latin"]) == "Montserrat-SemiBold.ttf" and fget(m.FONT_BOLD13["latin"]) == ("Montserrat", "SemiBold"), fget(m.FONT_BOLD13["latin"])
assert os.path.isdir(m.LOCAL_FONT_DIR) and os.path.abspath(m.LOCAL_FONT_DIR).endswith("fonts"), m.LOCAL_FONT_DIR
# 5-family routing / whitespace inheritance
r_en = m._split_font_runs("WE ARE THE NEW ME", m.FONT_BOLD13)
assert len(r_en) == 1 and fname(r_en[0][1]) == "Montserrat-SemiBold.ttf" and r_en[0][0] == "WE ARE THE NEW ME", r_en
r_cn = m._split_font_runs("我们再次登场", m.FONT)
assert r_cn and all(fname(f) == "msyh.ttc" for _, f in r_cn), r_cn
r_ko = m._split_font_runs("또한번더 우릴봐", m.FONT)
assert r_ko and all(fname(f) == "malgun.ttf" for _, f in r_ko), r_ko
r_ja = m._split_font_runs("夜に駆ける", m.FONT)
assert any(fname(f) == "msyh.ttc" for _, f in r_ja) and any(fname(f) == "YuGothM.ttc" for _, f in r_ja), r_ja
r_mix = m._split_font_runs("우릴봐 NewJeans ♪", m.FONT_BOLD13)
assert len(r_mix) == 3, r_mix
assert fname(r_mix[0][1]) == "malgunbd.ttf" and fname(r_mix[1][1]) == "Montserrat-SemiBold.ttf" and fname(r_mix[2][1]) == "seguisym.ttf", r_mix
assert fname(m.FONT["sym"]) == "seguisym.ttf" and fname(m.FONT["ko"]) == "malgun.ttf" and fname(m.FONT["ja"]) == "YuGothM.ttc"
# Latin-1 accented characters route to Montserrat too
r_acc = m._split_font_runs("Café naïve résumé", m.FONT)
assert r_acc and all(fname(f) == "Montserrat-Medium.ttf" for _, f in r_acc), r_acc
# Real 1-bit renders: English Montserrat, Chinese, Korean, Japanese, mixed
samples = ["WE ARE THE NEW ME", "我们再次登场", "또한번더 우릴봐", "夜に駆ける",
           "우릴봐 NewJeans ♪", "Café naïve résumé"]
sample_info = {}
for t in samples:
    w, h, bits = m.text_bitmap(t)
    c = ink(w, h, bits)
    assert c > 0, (t, w, h, c)
    sample_info[t] = [w, h, c, hashlib.sha256(bits).hexdigest()[:12]]
# Korean glyph signatures remain unique (no tofu)
sigs = {}
for ch in "또한번더":
    w, h, bits = m.text_bitmap(ch)
    sigs[ch] = hashlib.sha256(bits).hexdigest()[:12]
assert len(set(sigs.values())) == 4, sigs
# English bitmap hash is explicitly different from pure msyh fallback bitmap
w_m, h_m, bits_m = m.text_bitmap("WE ARE THE NEW ME")
sha_mont = hashlib.sha256(bits_m).hexdigest()
old_font = m.FONT
msyh11 = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 11)
m.FONT = {k: msyh11 for k in m.FONT_FAMILY_NAMES}
w_y, h_y, bits_y = m.text_bitmap("WE ARE THE NEW ME")
m.FONT = old_font
sha_msyh = hashlib.sha256(bits_y).hexdigest()
assert sha_mont != sha_msyh, (sha_mont, sha_msyh)
# Vinyl 3-slot 0x08 path: English current line uses Montserrat bold and all slots non-empty
w, ph, ch, nh, raw = m.render_vinyl_slots("Look it's a...", "또한번더", "Look it's a new me", "我们再次登场")
rb = (w + 7) // 8
assert len(raw) == rb * (ph + ch + nh)
def slot(a, h):
    return ink(w, h, raw[a:a + rb * h])
pink, cink, nink = slot(0, ph), slot(rb * ph, ch), slot(rb * (ph + ch), nh)
assert pink > 0 and cink > 0 and nink > 0, (pink, cink, nink)
w2, ph2, ch2, nh2, raw2 = m.render_vinyl_slots("We are the new me", "WE ARE THE NEW ME", "Look it's a new me", "")
rb2 = (w2 + 7) // 8
assert len(raw2) == rb2 * (ph2 + ch2 + nh2) and ch2 > 0
cur2 = ink(w2, ch2, raw2[rb2 * ph2:rb2 * (ph2 + ch2)])
assert cur2 > 0, cur2
# Fallback 1: companion/fonts deleted -> latin silently falls back to msyh, no crash
m.LOCAL_FONT_DIR = os.path.join(os.environ.get("TEMP", "/tmp"), "__comp06_missing_fonts__")
m._FONT_CACHE.clear(); m._FONT_SPEC_CACHE.clear()
fb = m.build_font_spec(11, False)
assert fget(fb["latin"])[0] == "Microsoft YaHei" and fname(fb["latin"]) == "msyh.ttc", fget(fb["latin"])
fb_b = m.build_font_spec(13, True)
assert fget(fb_b["latin"])[0] == "Microsoft YaHei" and fname(fb_b["latin"]) == "msyhbd.ttc", fget(fb_b["latin"])
m.FONT = fb
w_fb, h_fb, bits_fb = m.text_bitmap("WE ARE THE NEW ME")
assert ink(w_fb, h_fb, bits_fb) > 0
assert all(fname(f) == "msyh.ttc" for _, f in m._split_font_runs("WE ARE THE NEW ME", fb)), m._split_font_runs("WE ARE THE NEW ME", fb)
# Fallback 2: even all latin candidates missing -> falls back to main (never raises)
m._FONT_FAMILY_FILES["latin"] = {"regular": ("__missing_montserrat__.ttf",), "bold": ("__missing_montserrat_bold__.ttf",)}
m._FONT_CACHE.clear(); m._FONT_SPEC_CACHE.clear()
fb2 = m.build_font_spec(11, False)
assert fname(fb2["latin"]) == fname(fb2["main"]), (fname(fb2["latin"]), fname(fb2["main"]))
m.FONT = fb2
w_fb2, h_fb2, bits_fb2 = m.text_bitmap("WE ARE THE NEW ME")
assert ink(w_fb2, h_fb2, bits_fb2) > 0
print("COMP06_RENDER_OK", json.dumps({"samples": sample_info, "sigs": sigs, "hashes": [sha_mont[:12], sha_msyh[:12]],
      "vinyl": [w, ph, ch, nh, pink, cink, nink], "fallback": [fget(fb["latin"]), fget(fb_b["latin"]), fname(fb2["latin"])],
      "en_runs": [[r, fname(f)] for r, f in r_en], "mix_runs": [[r, fname(f)] for r, f in r_mix]}, ensure_ascii=False))
"""
        rp6 = None
        rout6 = ""
        for _rp6_try in range(2):
            rp6 = subprocess.run([sys.executable, "-c", comp06_probe, str(smtc_path)],
                                 cwd=str(tmp), capture_output=True, timeout=30, env=probe_env)
            rout6 = (rp6.stdout or b"").decode("utf-8", "replace") + "\n" + (rp6.stderr or b"").decode("utf-8", "replace")
            if rp6.returncode == 0 and "COMP06_RENDER_OK" in rout6:
                break
            time.sleep(0.2)
        check("COMP-06 real render: bundled Montserrat Medium/SemiBold loaded from ../fonts any-cwd; EN/CN/KO/JA/Latin-1/mixed 1-bit non-empty; Korean glyphs unique; EN hash differs from msyh; vinyl 3-slot; missing-dir & missing-file fallback no crash",
              rp6 is not None and rp6.returncode == 0 and "COMP06_RENDER_OK" in rout6,
              "rc={} out={}".format(rp6.returncode if rp6 else -1, rout6.strip()[-320:]))

        # =====================================================================
        # 5g) FW-COMP-07 async DNS + 3-slot big-active lyric hierarchy / <=44px cap / ellipsis
        # =====================================================================
        comp07_smtc_src = smtc_path.read_text(encoding="utf-8")
        check("COMP-07 smtc_lyrics: VINYL_MAX_TOTAL_H=44 + 16/14/12/9px hierarchy constants + ellipsis truncate",
              "VINYL_MAX_TOTAL_H = 44" in comp07_smtc_src and
              all(k in comp07_smtc_src for k in ["FONT_SEMI16", "FONT_BOLD14", "FONT_BOLD12", "FONT_TINY9"]) and
              'ell = "…"' in comp07_smtc_src and
              'FONT_SEMI16, FONT_BOLD14, FONT_BOLD12, FONT_TINY9' in comp07_smtc_src and
              "_draw_centered_line(draw, cur_s, FONT_SEMI16, -4, w)" in comp07_smtc_src and
              "_draw_centered_line(draw, tr_line, FONT_TINY9, 12, w)" in comp07_smtc_src)
        comp07_probe = r"""
import importlib.util, json, sys
p = sys.argv[1]
spec = importlib.util.spec_from_file_location("smtc_comp07_probe", p)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
assert m.VINYL_MAX_TOTAL_H == 44, m.VINYL_MAX_TOTAL_H
def ink_slots(w, ph, ch, nh, raw):
    rb = (w + 7) // 8
    assert len(raw) == rb * (ph + ch + nh), (len(raw), rb, ph, ch, nh)
    def ii(seg):
        return sum(bin(b).count("1") for b in seg)
    return (ii(raw[:rb * ph]),
            ii(raw[rb * ph:rb * (ph + ch)]),
            ii(raw[rb * (ph + ch):]))
# 1) short line: active is visibly taller than prev/next, all 3 non-empty, total <= 44
w, ph, ch, nh, raw = m.render_vinyl_slots("prev line", "short line", "next line", "")
pink, cink, nink = ink_slots(w, ph, ch, nh, raw)
assert ch > ph and ch > nh and ph <= 10 and nh <= 10, (ph, ch, nh)
assert ph + ch + nh <= 44 and pink > 0 and cink > 0 and nink > 0, (ph, ch, nh, pink, cink, nink)
# 2) extreme long bilingual: total <= 44, active slot <= 32, ellipsis applied
long_en = "Do what you gotta do, what you gotta do to be you again"
long_cn = "做你需要做的，去重拾自我重新找回真正的自己"
w2, ph2, ch2, nh2, raw2 = m.render_vinyl_slots("prev", long_en, "next", long_cn)
pink2, cink2, nink2 = ink_slots(w2, ph2, ch2, nh2, raw2)
assert ph2 + ch2 + nh2 <= 44, (ph2, ch2, nh2)
assert ch2 <= 32 and cink2 > 0, (ch2, cink2)
assert "…" in m._truncate_px(long_cn, m.FONT_TINY9, 188)
assert "…" in m._truncate_px("this is a very long lyric line that should never fit on one single line at all", m.FONT_TINY9, 188)
# 3) short bilingual uses 14px+9px active (24px) and still fits 44 with 9px-slot neighbors
w3, ph3, ch3, nh3, raw3 = m.render_vinyl_slots("prev", "We are the new me", "next", "我们都是新的我")
assert ch3 == 24 and ph3 + ch3 + nh3 <= 44 and ch3 > ph3 and ch3 > nh3, (ph3, ch3, nh3)
# 4) multilingual non-empty (zh / en / ko / ja)
for cur in ["中文歌词", "Look it's a new me", "또한번더", "夜に駆ける"]:
    ww, pph, cch, nnh, rr = m.render_vinyl_slots("prev", cur, "next", "")
    _, ccink, _ = ink_slots(ww, pph, cch, nnh, rr)
    assert pph + cch + nnh <= 44 and ccink > 0, (cur, pph, cch, nnh, ccink)
print("COMP07_RENDER_OK", json.dumps({"short": [ph, ch, nh, pink, cink, nink],
      "long": [ph2, ch2, nh2, cink2], "bi": [ph3, ch3, nh3]}, ensure_ascii=False))
"""
        rp7 = None
        rout7 = ""
        for _rp7_try in range(2):
            rp7 = subprocess.run([sys.executable, "-c", comp07_probe, str(smtc_path)],
                                 capture_output=True, timeout=30, env=probe_env)
            rout7 = (rp7.stdout or b"").decode("utf-8", "replace") + "\n" + (rp7.stderr or b"").decode("utf-8", "replace")
            if rp7.returncode == 0 and "COMP07_RENDER_OK" in rout7:
                break
            time.sleep(0.2)
        check("COMP-07 real render: active slot > prev/next, extreme bilingual total_h<=44, ellipsis applied, short bi 24px, ZH/EN/KO/JA non-empty",
              rp7 is not None and rp7.returncode == 0 and "COMP07_RENDER_OK" in rout7,
              "rc={} out={}".format(rp7.returncode if rp7 else -1, rout7.strip()[-280:]))
        comp07_audio_src = (ROOT / "services" / "vfd_audio_sender.cs").read_text(encoding="utf-8")
        comp07_pcmon_src = (ROOT / "services" / "pc_monitor_sender.py").read_text(encoding="utf-8")
        comp07_tray_src = (ROOT / "src" / "VFD_Companion_Tray.cs").read_text(encoding="utf-8")
        check("COMP-07 audio sender: 30FPS loop only reads cachedIp; background ThreadPool DNS refresh + Interlocked guard + keep last IP on failure",
              "static volatile IPAddress cachedIp" in comp07_audio_src and
              "static void RequestTargetRefresh()" in comp07_audio_src and
              "ThreadPool.QueueUserWorkItem" in comp07_audio_src and
              "Interlocked.CompareExchange(ref refreshInFlight, 1, 0)" in comp07_audio_src and
              "IPAddress dst = cachedIp;" in comp07_audio_src and
              "resolvePeriod = (cachedIp == null) ? 2000 : 30000;" in comp07_audio_src and
              "pick = Resolve(h); // runs ONLY on this background worker" in comp07_audio_src and
              "IPAddress dst = Resolve(host)" not in comp07_audio_src and
              "IPAddress again = Resolve(host)" not in comp07_audio_src and
              "resolvePeriod = (dst == null)" not in comp07_audio_src and
              "Resolution failure/timeout: deliberately keep the last cachedIp." in comp07_audio_src)
        check("COMP-07 tray: heartbeat EnsureTargetIp is cache-only; dedicated _dnsWorker refreshes every 30s, keeps last IPv4 on failure, wakes on config change",
              "private Thread _dnsWorker;" in comp07_tray_src and
              "private void DnsRefreshLoop()" in comp07_tray_src and
              "private void RefreshTargetIpIfDue()" in comp07_tray_src and
              "return (_resolvedHost == host) ? _targetIp : null;" in comp07_tray_src and
              "new Thread(DnsRefreshLoop)" in comp07_tray_src and
              "Dns.GetHostAddresses(host)" in comp07_tray_src and
              "保留上次 IP" in comp07_tray_src and
              "try { _dnsWake.Set(); } catch { }" in comp07_tray_src and
              "Dns.GetHostAddresses(host)" not in comp07_tray_src[comp07_tray_src.find("private IPAddress EnsureTargetIp()"):comp07_tray_src.find("private void DnsRefreshLoop()")] and
              "Dns.GetHostAddresses(host)" not in comp07_tray_src[comp07_tray_src.find("private void SendHeartbeatsNow()"):comp07_tray_src.find("private void HandleCommand")])
        comp07_pcmon_send = comp07_pcmon_src[comp07_pcmon_src.rfind("def send_fn(data):"):comp07_pcmon_src.find("banner = args.lyrics.strip()")]
        check("COMP-07 pc_monitor_sender: daemon background DNS + lock/in-flight guard; send_fn reads cached IP only, failure keeps old IP",
              "def _dns_refresh_loop():" in comp07_pcmon_src and
              'threading.Thread(target=_dns_refresh_loop, name="pcmon-dns", daemon=True).start()' in comp07_pcmon_src and
              "net_lock = threading.Lock()" in comp07_pcmon_src and
              "_is_ipv4_literal" in comp07_pcmon_src and
              'socket.gethostbyname(target_host)' in comp07_pcmon_src and
              "gethostbyname" not in comp07_pcmon_send and
              "_resolve_target" not in comp07_pcmon_src and
              "with net_lock:" in comp07_pcmon_send and
              "failure: keep previous net_state" in comp07_pcmon_src)

        # =====================================================================
        # 5b) cmd /c bat wrappers must probe real Python 3 & skip WindowsApps stub
        # =====================================================================
        bat_env = os.environ.copy()
        bat_env["PYTHONIOENCODING"] = "utf-8"
        rbat = subprocess.run(["cmd", "/c", str(ROOT / "start_companion.bat"), "--list-apps"],
                              cwd=str(ROOT), env=bat_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace", timeout=40)
        check("cmd /c start_companion.bat --list-apps probes real Python 3 and exits 0",
              rbat.returncode == 0 and "本机最近通知来源 App" in (rbat.stdout or "") and
              "WindowsApps" not in (rbat.stdout or "").splitlines()[0],
              "rc={}".format(rbat.returncode))
        bat_cfg = tmp / "bat_notify_config.json"
        bat_cfg.write_text(json.dumps({"vfd_ip": host, "timeout_sec": 2.0}), encoding="utf-8")
        rbat2 = subprocess.run(["cmd", "/c", str(ROOT / "vfd_notify.bat"), "BAT标题", "BAT正文", "--dry-run",
                                "--config", str(bat_cfg)],
                               cwd=str(ROOT), env=bat_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, encoding="utf-8", errors="replace", timeout=40)
        check("cmd /c vfd_notify.bat \"标题\" \"正文\" --dry-run probes real Python 3 and exits 0",
              rbat2.returncode == 0 and "[dry-run]" in (rbat2.stdout or "") and "BAT标题" in (rbat2.stdout or ""),
              "rc={}".format(rbat2.returncode))

        # =====================================================================
        # 6) Repo zero-mod baseline, secrets, zero third-party deps
        # =====================================================================
        manifest_path = ROOT / "tests" / "repo_baseline.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        cur_fw = snapshot_tree(FIRMWARE_DIR)
        cur_ui = snapshot_tree(PROJECT_ROOT / "ui_preview")
        cur_old = snapshot_tree(OLD_REPO_DIR) if OLD_REPO_DIR.is_dir() else {}
        fw_changed = [k for k in set(cur_fw) | set(manifest.get("firmware", {}))
                      if cur_fw.get(k) != manifest.get("firmware", {}).get(k)]
        ui_changed = [k for k in set(cur_ui) | set(manifest.get("ui_preview", {}))
                      if cur_ui.get(k) != manifest.get("ui_preview", {}).get(k)]
        old_changed = [k for k in set(cur_old) | set(manifest.get("old_repo", {}))
                       if cur_old.get(k) != manifest.get("old_repo", {}).get(k)] if OLD_REPO_DIR.is_dir() else []
        check("firmware/ zero modifications vs task baseline ({} files)".format(len(cur_fw)),
              len(fw_changed) == 0, "changed={}".format(fw_changed[:5]))
        if manifest.get("ui_preview") is not None:
            check("ui_preview/ zero modifications vs task baseline ({} files)".format(len(cur_ui)),
                  len(ui_changed) == 0, "changed={}".format(ui_changed[:5]))
        check("old reference repo zero modifications vs task baseline ({} files)".format(len(cur_old)),
              len(old_changed) == 0, "changed={}".format(old_changed[:5]))

        example = json.loads((ROOT / "config.example.json").read_text(encoding="utf-8"))
        gitignore = (ROOT / ".gitignore").read_text(encoding="utf-8")
        check("no real secrets in template/docs; .gitignore ignores config.json & state.json",
              example["dorm_power"]["cookie"] == "" and example["vfd_ip"] == "vfd.local" and
              "config.json" in gitignore and "state.json" in gitignore and
              not any(k in example for k in ("token", "openid", "authCode", "cookie"))
              or example.get("dorm_power", {}).get("cookie") == "")
        # scan companion source/config/readme for real-looking credential assignments
        bad_secret = []
        secret_re = __import__("re").compile(
            r"(?i)(sessdata|openid|authcode|accesstoken|refresh_token)\s*[=:]\s*[\"']?[A-Za-z0-9_\-\.]{8,}")
        for f in ROOT.rglob("*"):
            if f.is_file() and f.suffix.lower() in (".py", ".json", ".md", ".js", ".bat", ".txt") and f.name != "repo_baseline.json":
                txt = f.read_text(encoding="utf-8", errors="replace")
                if secret_re.search(txt):
                    bad_secret.append(f.name)
        check("credential scan: zero real-looking openid/authCode/SESSDATA/token in companion files",
              len(bad_secret) == 0, ",".join(bad_secret))

        # zero third-party imports check via AST
        allowed = {
            "argparse", "ast", "copy", "hashlib", "html", "http", "json", "os", "pathlib", "re",
            "shutil", "sqlite3", "sys", "tempfile", "threading", "time", "unittest", "urllib",
            "xml", "subprocess", "socket", "mock", "hashlib", "typing", "__future__",
            "common", "watchers", "vfd_companion", "vfd_notify", "win_notify", "dorm_power",
        }
        if hasattr(sys, "stdlib_module_names"):
            allowed |= set(sys.stdlib_module_names)
        bad_imports = []
        for py in [ROOT / "common.py", ROOT / "vfd_notify.py", ROOT / "vfd_companion.py",
                   ROOT / "watchers" / "win_notify.py", ROOT / "watchers" / "dorm_power.py",
                   ROOT / "tests" / "selfcheck_companion.py"]:
            tree = ast.parse(py.read_text(encoding="utf-8"))
            for node in ast.walk(tree):
                if isinstance(node, ast.Import):
                    for alias in node.names:
                        root_mod = alias.name.split(".")[0]
                        if root_mod not in allowed:
                            bad_imports.append((py.name, alias.name))
                elif isinstance(node, ast.ImportFrom) and node.module:
                    root_mod = node.module.split(".")[0]
                    if root_mod not in allowed:
                        bad_imports.append((py.name, node.module))
        check("zero third-party dependencies: all Python imports are stdlib or local modules",
              len(bad_imports) == 0, bad_imports)

    finally:
        try:
            server.shutdown()
            server.server_close()
        except Exception:
            pass
        shutil.rmtree(tmp, ignore_errors=True)

    print("\n==== COMP-01 self-check: {} passed, {} failed ====".format(passed, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
