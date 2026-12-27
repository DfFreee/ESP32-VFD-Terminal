# -*- coding: utf-8 -*-
"""GP1247AI V4.0 PC Companion — unified entry.

Threads (zero third-party deps):
  * Windows notification read-only bridge -> POST /api/notify
  * Dormitory electricity balance plugin skeleton -> POST /api/card/<slot> + low alert

Usage:
  python vfd_companion.py
  python vfd_companion.py --dry-run
  python vfd_companion.py --list-apps
  python vfd_companion.py --once-power
  python vfd_companion.py --config D:/path/config.json
"""
from __future__ import annotations

import argparse
import sys
import threading
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(BASE_DIR))
import common  # noqa: E402
from watchers import dorm_power, win_notify  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="GP1247AI PC 伴侣工具箱（Windows 通知桥 + 电费插件）")
    ap.add_argument("--config", default=None, help="config.json 路径（缺失时自动由 config.example.json 生成）")
    ap.add_argument("--dry-run", action="store_true", help="仅终端打印，不向 VFD 发请求")
    ap.add_argument("--list-apps", action="store_true", help="只读列出本机最近通知来源 App 与 5 条脱敏预览")
    ap.add_argument("--once-power", action="store_true", help="手动立刻跑一次电费采集/推送测试")
    args = ap.parse_args(argv)

    if args.list_apps:
        try:
            win_notify.list_apps()
            return 0
        except Exception as e:
            common.log("companion", "列出通知来源失败: {}".format(e))
            return 1

    cfg = common.ensure_config(args.config, lambda m: common.log("config", m))
    cfg_path = Path(args.config).resolve() if args.config else common.DEFAULT_CONFIG_PATH
    if args.once_power:
        watcher = dorm_power.DormPowerWatcher(config=cfg, dry_run=args.dry_run)
        res = watcher.run_once(force=True)
        if not res.get("ok"):
            common.log("companion", "电费手动测试失败: {}".format(res.get("error", "unknown")))
            return 1
        common.log("companion", "电费手动测试完成: 余额 {:.2f} | 信息卡={} | 低余额告警={} | dry_run={}".format(
            res.get("balance", 0.0), res.get("card_ok"), res.get("alert_sent"), args.dry_run))
        return 0

    nb_enabled = bool(cfg.get("notify_bridge", {}).get("enabled", True))
    dp_enabled = bool(cfg.get("dorm_power", {}).get("enabled", False))
    common.log("companion", "配置: {} | VFD: {} | 通知桥={} | 电费插件={} | dry_run={}".format(
        cfg_path, cfg.get("vfd_ip", ""), nb_enabled, dp_enabled, args.dry_run))
    if not nb_enabled and not dp_enabled:
        common.log("companion", "两个模块均未启用（notify_bridge.enabled / dorm_power.enabled），退出")
        return 0

    stop = threading.Event()
    threads = []
    if nb_enabled:
        watcher = win_notify.WinNotifyWatcher(config=cfg, dry_run=args.dry_run)
        t = threading.Thread(target=watcher.run, kwargs={"stop_event": stop}, name="win_notify", daemon=True)
        t.start()
        threads.append(t)
    if dp_enabled:
        watcher = dorm_power.DormPowerWatcher(config=cfg, config_path=cfg_path, dry_run=args.dry_run)
        t = threading.Thread(target=watcher.run, kwargs={"stop_event": stop}, name="dorm_power", daemon=True)
        t.start()
        threads.append(t)

    common.log("companion", "启动完成，Ctrl+C 退出")
    try:
        while any(t.is_alive() for t in threads):
            stop.wait(0.5)
    except KeyboardInterrupt:
        common.log("companion", "收到退出信号，正在安全停止...")
        stop.set()
        for t in threads:
            t.join(timeout=2.0)
        common.log("companion", "已停止")
    return 0


if __name__ == "__main__":
    sys.exit(main())
