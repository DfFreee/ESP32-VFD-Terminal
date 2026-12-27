# -*- coding: utf-8 -*-
"""Dormitory electricity balance watcher (generic API plugin skeleton).

Zero third-party dependencies. Polls the configured school power API every
interval_min (1..1440), parses balance via dot-path JSON or regex, estimates
recent-24h daily usage & remaining days from local state.json snapshots, pushes
to /api/card/<slot>, and raises one high-priority /api/notify alert per day
when balance falls below low_threshold_yuan.
"""
from __future__ import annotations

import argparse
import os
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import common  # noqa: E402


def clamp_interval(v):
    try:
        return max(1, min(1440, int(float(v))))
    except Exception:
        return 30


def clamp_slot(v):
    try:
        return max(0, min(3, int(v)))
    except Exception:
        return 0


class DormPowerWatcher:
    def __init__(self, config=None, config_path=None, state_path=None, dry_run=False,
                 logger=None, poster_card=None, poster_notify=None, fetcher=None, now_fn=None):
        self.config_path = Path(config_path).resolve() if config_path else None
        self.cfg = config if config is not None else common.ensure_config(config_path, logger)
        self.dp = self.cfg.get("dorm_power", {})
        self._cfg_stat = self._config_stat() if self.config_path else None
        self.dry_run = bool(dry_run)
        self.logger = logger or (lambda msg: common.log("dorm", msg))
        if state_path is None:
            env_state = os.environ.get("VFD_COMPANION_STATE")
            state_path = Path(env_state) if env_state else common.DEFAULT_STATE_PATH
        self.state_path = Path(state_path)
        self._poster_card = poster_card
        self._poster_notify = poster_notify
        self._fetcher = fetcher
        self.now_fn = now_fn or time.time

    def _config_stat(self):
        try:
            st = self.config_path.stat()
            return (st.st_mtime_ns, st.st_size)
        except Exception:
            return None

    def reload_config_if_changed(self):
        """FW-COMP-03: reload full cfg + dorm_power (vfd_ip/timeout/enabled/interval all live)."""
        if not self.config_path:
            return False
        stat = self._config_stat()
        if stat is None or stat == self._cfg_stat:
            return False
        self._cfg_stat = stat
        try:
            fresh = common.ensure_config(self.config_path, self.logger)
        except Exception as e:
            self.logger("电费配置热重载失败（沿用旧配置）: {}".format(e))
            return False
        self.cfg = fresh
        self.dp = fresh.get("dorm_power", {}) if isinstance(fresh.get("dorm_power"), dict) else {}
        self.logger("电费配置已热重载: vfd_ip={} enabled={} interval={}min".format(
            fresh.get("vfd_ip"), self.dp.get("enabled", False), self.dp.get("interval_min", 30)))
        return True

    def _fetch(self):
        if self._fetcher is not None:
            return self._fetcher()
        return common.fetch_url_response(self.dp, timeout=8.0)

    def _post_card(self, fields):
        if self._poster_card is not None:
            return self._poster_card(fields)
        timeout = float(self.cfg.get("timeout_sec", 3.0) or 3.0)
        slot = clamp_slot(self.dp.get("card_slot", 0))
        return common.post_form(self.cfg.get("vfd_ip", ""), "/api/card/{}".format(slot), fields, timeout=timeout)

    def _post_notify(self, fields):
        if self._poster_notify is not None:
            return self._poster_notify(fields)
        timeout = float(self.cfg.get("timeout_sec", 3.0) or 3.0)
        return common.post_form(self.cfg.get("vfd_ip", ""), "/api/notify", fields, timeout=timeout)

    @staticmethod
    def _estimate(history, now, latest_balance):
        """Estimate daily usage (yuan/day) & remaining days from local snapshots."""
        pts = []
        for p in history:
            try:
                ts = float(p.get("ts"))
                bal = float(p.get("balance"))
            except Exception:
                continue
            if ts < now + 1.0:
                pts.append({"ts": ts, "balance": bal})
        pts.sort(key=lambda x: x["ts"])
        refs = [p for p in pts if p["ts"] <= now - 300.0]
        if not refs:
            refs = [p for p in pts if p["ts"] < now - 5.0]
        if not refs:
            return None, None
        # Prefer the snapshot closest to 24h ago (recent-24h daily average).
        ref = min(refs, key=lambda p: abs((now - p["ts"]) - 86400.0))
        span = now - ref["ts"]
        if span <= 0:
            return None, None
        consumed = ref["balance"] - latest_balance
        if consumed <= 0:
            return 0.0, None
        daily = consumed * 86400.0 / span
        if daily <= 0:
            return 0.0, None
        days = latest_balance / daily
        return daily, days

    def run_once(self, now=None, force=False):
        """Run one power check. Returns a result dict (never raises for network/parse errors)."""
        if not self.dp.get("enabled", False) and not force:
            return {"ok": True, "skipped": True, "reason": "disabled"}
        url = str(self.dp.get("url") or "").strip()
        if not url:
            self.logger("dorm_power.url 未配置，跳过电费采集（请按 README F12 抓包后填入）")
            return {"ok": False, "error": "url_not_configured"}
        now = float(now if now is not None else self.now_fn())
        try:
            resp = self._fetch()
            text = resp[1] if isinstance(resp, (tuple, list)) and len(resp) >= 2 else str(resp)
            balance = common.parse_balance(text, self.dp)
        except Exception as e:
            self.logger("电费接口请求/解析失败: {}".format(e))
            return {"ok": False, "error": str(e)}

        state = common.load_state(self.state_path)
        dorm = state.get("dorm_power")
        if not isinstance(dorm, dict):
            dorm = {}
        history = dorm.get("history")
        if not isinstance(history, list):
            history = []
        history.append({"ts": now, "balance": round(balance, 4)})
        # prune > 30 days and cap memory
        history = [p for p in history if isinstance(p, dict) and float(p.get("ts", 0)) >= now - 30 * 86400][-500:]
        daily_avg, days_left = self._estimate(history, now, balance)

        unit = str(self.dp.get("unit") or "元")
        badge = str(self.dp.get("badge") or "电费")
        title = str(self.dp.get("title") or "宿舍电费")
        value_text = "{:.2f} {}".format(balance, unit)
        if days_left is None:
            sub_text = "约 -- 天" if daily_avg is None else "约 99+ 天"
        else:
            sub_text = "约 {:.1f} 天".format(days_left)
        card_fields = {
            "badge": common.truncate_utf8(badge, 15),
            "title": common.truncate_utf8(title, 27),
            "value": common.truncate_utf8(value_text, 31),
            "sub": common.truncate_utf8(sub_text, 27),
        }
        if daily_avg is not None:
            self.logger("余额 {:.2f} {} | 近24h日均 {:.2f} {}/天 | 约 {} 天".format(
                balance, unit, daily_avg, unit, "未知" if days_left is None else "{:.1f}".format(days_left)))
        else:
            self.logger("余额 {:.2f} {} | 历史快照不足，暂无法估算剩余天数".format(balance, unit))

        result = {
            "ok": True,
            "balance": balance,
            "daily_avg": daily_avg,
            "days_left": days_left,
            "card_fields": card_fields,
            "card_ok": False,
            "alert_sent": False,
            "alert_fields": None,
            "dry_run": self.dry_run,
        }
        if self.dry_run:
            self.logger("[DRY-RUN] 将 POST /api/card/{} {}".format(
                clamp_slot(self.dp.get("card_slot", 0)), card_fields))
        else:
            try:
                status, resp_text = self._post_card(card_fields)
                result["card_ok"] = 200 <= int(status) < 300
                self.logger("推送信息卡槽 {} -> HTTP {} {}".format(
                    clamp_slot(self.dp.get("card_slot", 0)), status, (resp_text or "")[:80]))
            except Exception as e:
                self.logger("设备离线/信息卡推送失败（不崩溃）: {}".format(e))

        threshold = float(self.dp.get("low_threshold_yuan", 15.0) or 0.0)
        today = time.strftime("%Y-%m-%d", time.localtime(now))
        if balance < threshold and dorm.get("last_alert_date") != today:
            tip = "预计{}".format(sub_text) if days_left is not None else sub_text
            alert_body = "当前余额 {:.2f} {}，低于 {:.1f} {}，{}".format(balance, unit, threshold, unit, tip)
            alert_fields = common.effective_notify_fields(
                "DormPower", "{}余额不足".format(title), alert_body, 1, 3)
            result["alert_fields"] = alert_fields
            if self.dry_run:
                self.logger("[DRY-RUN] 将发送低余额高优告警 {}".format(alert_fields))
            else:
                try:
                    nstatus, nresp = self._post_notify(alert_fields)
                    if 200 <= int(nstatus) < 300:
                        result["alert_sent"] = True
                        dorm["last_alert_date"] = today
                    self.logger("低余额高优告警 -> HTTP {} {}".format(nstatus, (nresp or "")[:80]))
                except Exception as e:
                    self.logger("低余额告警推送失败（下轮重试，不崩溃）: {}".format(e))

        dorm["history"] = history
        dorm["last_run"] = now
        dorm["last_balance"] = balance
        dorm["daily_avg_yuan"] = daily_avg
        dorm["days_left"] = days_left
        state["dorm_power"] = dorm
        if not self.dry_run:
            try:
                common.save_json_atomic(self.state_path, state)
            except Exception as e:
                self.logger("写入 state.json 失败: {}".format(e))
        return result

    def run(self, stop_event=None):
        interval_min = clamp_interval(self.dp.get("interval_min", 30))
        self.logger("电费采集任务启动 | 间隔 {} 分钟 | 槽位 {} | dry_run={} | enabled={}".format(
            interval_min, clamp_slot(self.dp.get("card_slot", 0)), self.dry_run, self.dp.get("enabled", False)))
        next_due = time.time()
        while True:
            if stop_event is not None and stop_event.is_set():
                break
            # FW-COMP-03: always check config changes, including while disabled -> can enable dynamically
            self.reload_config_if_changed()
            now = time.time()
            if not self.dp.get("enabled", False):
                if stop_event is not None:
                    stop_event.wait(1.0)
                else:
                    time.sleep(1.0)
                next_due = time.time()
                continue
            if now >= next_due:
                self.run_once(now=now)
                interval_min = clamp_interval(self.dp.get("interval_min", 30))
                next_due = time.time() + interval_min * 60.0
            wait = max(0.2, min(5.0, next_due - time.time()))
            if stop_event is not None:
                stop_event.wait(wait)
            else:
                time.sleep(wait)


def main(argv=None):
    ap = argparse.ArgumentParser(description="GP1247AI 宿舍电费采集插件骨架")
    ap.add_argument("--config", default=None, help="config.json 路径")
    ap.add_argument("--once", action="store_true", help="立即跑一次")
    ap.add_argument("--dry-run", action="store_true", help="仅打印不推送")
    args = ap.parse_args(argv)
    cfg = common.ensure_config(args.config, lambda m: common.log("dorm", m))
    watcher = DormPowerWatcher(config=cfg, config_path=args.config, dry_run=args.dry_run)
    try:
        if args.once:
            res = watcher.run_once(force=True)
            return 0 if res.get("ok") else 1
        watcher.run()
    except KeyboardInterrupt:
        common.log("dorm", "收到退出信号，已安全停止")
    return 0


if __name__ == "__main__":
    sys.exit(main())
