#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_faces.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""What every widget of the interface reads and which colours it takes in a state of the view-model, with no picture library: the one place that both the reference rendering
(tools/ui_render.py, Pillow) and the generator of the LVGL screens (tools/ui_lvgl_gen.py, which writes the expected values the C test compares with) read, so the two cannot drift.

Evidence: simulator; nothing here has run on a display."""
from __future__ import annotations

import sys
from pathlib import Path
from typing import Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ui_model as model  # noqa: E402

SCENES = ("normal", "degraded", "stopped", "alarm", "listen_only", "locked")

# The events that reach each scene, in the grammar of ui_model.parse_event; every scene starts with a heartbeat at 0.
SCENE_EVENTS: dict[str, tuple[str, ...]] = {
    "normal": ("100 HB 0", "200 DOWN jog_arm", "300 HB 0"),
    "degraded": ("100 HB 0", "3000 TICK"),
    "stopped": ("100 DOWN stop", "150 ESTOP 1", "200 HB 0"),
    "alarm": ("100 HB 2", "200 CAN 0 120 30"),
    "listen_only": ("100 DOWN toggle_listen_only",),
    "locked": ("100 HB 0",),
}
SCENE_START = "0 HB 0"

# The signals that do not come from the view-model, as the reference rendering shows them (a stand-in reading), and the ones that read as "--" while the Jetson is away.
READINGS = {
    "ui.pin_digits": "••••", "robot.x_mm": "120.5", "robot.y_mm": "-48.0", "robot.z_mm": "15.2", "mcu.temperature_c": "41.5", "mcu.uptime_s": "128",
    "jetson.cpu_load_pct": "23", "jetson.temperature_c": "52.0",
}
JETSON_READINGS = ("jetson.cpu_load_pct", "jetson.temperature_c")
LEVEL_TONE_ALARM = {1: "warn", 2: "danger", 3: "danger"}
MODE_TONES = {0: "warn", 1: "ok", 2: "warn", 3: "danger", 4: "danger"}
BANNER_TONES = {0: "ok", 1: "warn", 2: "warn", 3: "warn", 4: "danger", 5: "danger", 6: "warn", 7: "danger", 8: "danger", 9: "warn"}
# A value widget takes the colour of its tone when it is a status chip (id starts with status_), a led, or shows one of these signals.
ALERT_SIGNALS = ("ui.mode", "jetson.safety_level", "ui.alarm_count")
TONES = ("plain", "ok", "warn", "danger", "muted")
# the signals computed from the view-model alone (the others are readings)
DERIVED = (
    "ui.mode", "ui.banner", "ui.listen_only", "ui.jog_armed", "ui.jog_arm_left_s", "ui.alarm_count", "ui.language", "ui.locked", "estop.latched", "stack.can_state",
    "stack.can_tx_errors", "stack.can_rx_errors", "robot.moving", "jetson.link", "jetson.age_ms", "jetson.spi_errors", "jetson.safety_level",
)


def scene_events(scene: str) -> tuple[str, ...]:
    if scene not in SCENE_EVENTS:
        raise ValueError(scene)
    return (SCENE_START, *SCENE_EVENTS[scene])


def scene_state(scene: str) -> model.State:
    """A state of the view-model reached through events, as the firmware would reach it."""
    cfg = model.load_config()
    if scene == "locked":
        cfg["operator_pin_enabled"] = 1
    state = model.State(cfg)
    state._derive()
    for text in scene_events(scene):
        now, name, args = model.parse_event(text)
        state.event(now, name, *args)
    return state


def values(state: model.State, t: Callable[[str], str]) -> dict[str, tuple[str, str]]:
    """signal id -> (text, tone) with tone in ok, warn, danger, muted, plain."""
    jetson_ok = state.link == 1
    link_text = {0: ("link.starting", "warn"), 1: ("link.ok", "ok"), 2: ("link.silent", "danger"), 3: ("link.spi_fault", "danger")}[state.link]
    bus_text = {0: ("link.ok", "ok"), 1: ("link.bus_warn", "warn"), 2: ("link.bus_off", "danger")}[state.bus]
    count = bin(state.alarms).count("1")
    level_key = "level." + model.ZONE_LEVELS[state.zone_level] if jetson_ok else "sys.not_confirmed"
    level_tone = "ok" if jetson_ok and state.zone_level == 0 else "muted" if not jetson_ok else "warn" if state.zone_level in (1, 3) else "danger"
    away = ("--", "muted")
    return {
        "ui.mode": (t("mode." + model.MODES[state.mode]), MODE_TONES[state.mode]),
        "ui.banner": (t("banner." + model.BANNERS[state.banner]), BANNER_TONES[state.banner]),
        "ui.listen_only": ("ON" if state.listen_only else "OFF", "warn" if state.listen_only else "plain"),
        "ui.jog_armed": (t("action.jog_armed") if state.jog_armed() else t("action.jog_not_armed"), "warn" if state.jog_armed() else "muted"),
        "ui.jog_arm_left_s": (str(max(0, (state.jog_armed_until - state.now + 999) // 1000)) if state.jog_armed() else "0", "plain"),
        "ui.alarm_count": (str(count), "danger" if count else "ok"),
        "ui.language": (t("settings.language_name"), "plain"),
        "ui.alarm_list": ("", "plain"),
        "ui.locked": ((t("lock.state_off"), "muted") if not state.cfg["operator_pin_enabled"] else (t("lock.state_locked"), "danger") if state.locked() else (t("lock.state_open"), "ok")),
        "ui.pin_digits": (READINGS["ui.pin_digits"], "plain"),
        "estop.latched": (t("stop.latched") if state.latched or state.stop_pending else t("link.ok"), "danger" if state.latched or state.stop_pending else "ok"),
        "stack.can_state": (t(bus_text[0]), bus_text[1]),
        "stack.can_tx_errors": (str(state.can_tx), "warn" if state.can_tx >= state.cfg["can_warn_errors"] else "plain"),
        "stack.can_rx_errors": (str(state.can_rx), "warn" if state.can_rx >= state.cfg["can_warn_errors"] else "plain"),
        "robot.moving": ("1" if state.moving else "0", "warn" if state.moving else "plain"),
        "robot.x_mm": (READINGS["robot.x_mm"], "plain"), "robot.y_mm": (READINGS["robot.y_mm"], "plain"), "robot.z_mm": (READINGS["robot.z_mm"], "plain"),
        "mcu.temperature_c": (READINGS["mcu.temperature_c"], "plain"), "mcu.uptime_s": (READINGS["mcu.uptime_s"], "plain"),
        "jetson.link": (t(link_text[0]), link_text[1]),
        "jetson.age_ms": (str(max(0, state.now - state.last_heartbeat)) if state.seen_heartbeat else "--", "plain"),
        "jetson.spi_errors": (str(state.spi_errors), "plain"),
        "jetson.safety_level": (t(level_key), level_tone),
        "jetson.cpu_load_pct": (READINGS["jetson.cpu_load_pct"] if jetson_ok else away[0], "plain" if jetson_ok else "muted"),
        "jetson.temperature_c": (READINGS["jetson.temperature_c"] if jetson_ok else away[0], "plain" if jetson_ok else "muted"),
        "jetson.camera_snapshot": ("", "plain"),
    }


def colour(theme: dict, tone: str) -> tuple[str, str]:
    """(fill, ink) of a tone."""
    return {
        "ok": (theme["ok"], theme["ok_text"]), "warn": (theme["warn"], theme["warn_text"]), "danger": (theme["danger"], theme["danger_text"]),
        "muted": (theme["disabled"], theme["disabled_text"]), "plain": (theme["surface"], theme["text"]),
    }[tone]


def action_enabled(action: dict | None, state: model.State) -> bool:
    """A command of the view-model is shown enabled while the view-model would not refuse it; a screen change or a pad key always is."""
    if action is None or action["kind"] == "nav":
        return True
    index = model.ACTIONS.index(action["id"]) if action["id"] in model.ACTIONS else -1
    return index < 0 or state.refusal(index) is None


def tone_mode(widget: dict) -> str:
    """How a value or a led takes the tone of its signal: any (every tone), alert (ok, warn and danger only) or none (always the plain colours)."""
    if widget["kind"] == "led" or widget["id"].startswith("status_"):
        return "any"
    if widget["kind"] == "value" and widget.get("signal") in ALERT_SIGNALS:
        return "alert"
    return "none"


def value_look(widget: dict, state: model.State, vals: dict[str, tuple[str, str]], theme: dict, t: Callable[[str], str]) -> tuple[str, str, str]:
    """(text, fill, ink) of a value or a led: the reading with its unit, in the colours its tone and kind give it."""
    text, tone = vals[widget["signal"]]
    if "value_signal" in widget and widget["signal"] == "ui.jog_armed":
        text = text + "  " + vals[widget["value_signal"]][0] + " " + t("unit.seconds")
    elif "unit_key" in widget and text != "--":
        text = text + " " + t(widget["unit_key"])
    mode = tone_mode(widget)
    if mode == "any" or (mode == "alert" and tone in ("danger", "warn", "ok")):
        fill, ink = colour(theme, tone)
    else:
        fill, ink = colour(theme, "plain")
    return text, fill, ink


def button_look(widget: dict, enabled: bool, theme: dict) -> tuple[str, str]:
    """(fill, ink) of a button."""
    stop = widget.get("action") == "stop"
    fill = theme["stop"] if stop else theme["surface"] if enabled else theme["disabled"]
    ink = theme["stop_text"] if stop else theme["text"] if enabled else theme["disabled_text"]
    return fill, ink


def tab_look(widget: dict, active_screen: str | None, theme: dict) -> tuple[bool, str, str]:
    """(selected, fill, ink) of a tab."""
    selected = widget["action"][4:] == active_screen
    return selected, theme["surface"] if selected else theme["background"], theme["text"] if selected else theme["text_muted"]
