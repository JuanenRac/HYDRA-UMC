#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_render.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Reference rendering of the screens of the interface on the PC: the data of src/ui_h757/spec and a state of the view-model (tools/ui_model.py) become a picture of the 1280x720 frame.

    python tools/ui_render.py <folder> [--scene normal|degraded|stopped|alarm|listen_only] [--language en] [--screen dashboard] [--all]

This is NOT the output of the library of the firmware: it draws the same widgets, positions, texts and colours with Pillow, so a screen that overflows, a text that does not fit its
box in some language or a state that reads wrong is seen before a display exists. The picture the firmware draws is a later phase and will be compared with it. Evidence: simulator.
Fonts: the first of the candidates below that exists, or the file named by HYDRA_UI_FONT_LATIN / HYDRA_UI_FONT_CJK."""
from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ui_faces  # noqa: E402
import ui_lvgl_gen  # noqa: E402
import ui_model as model  # noqa: E402
import ui_spec  # noqa: E402

LATIN_FONTS = ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "C:/Windows/Fonts/DejaVuSans.ttf", "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/System/Library/Fonts/Helvetica.ttc")
CJK_FONTS = {
    "ja": ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc#0", "C:/Windows/Fonts/YuGothR.ttc#0", "C:/Windows/Fonts/meiryo.ttc#0"),
    "zh": ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc#2", "C:/Windows/Fonts/msyh.ttc#0", "C:/Windows/Fonts/simsun.ttc#0"),
}
SCENES = ui_faces.SCENES
# The measures of the picture are the ones of config/ui_lvgl.cfg, the file the LVGL screens of the firmware are generated from, so the two draw the same boxes.
LAYOUT = ui_lvgl_gen.load_config()
GEOMETRY = LAYOUT["layout"]
BASE_SIZE = {key: value for key, value in LAYOUT["fonts"].items() if key != "stop"}
STOP_SIZE = LAYOUT["fonts"]["stop"]


class FontMissing(RuntimeError):
    pass


def find_font(language: str) -> tuple[str, int]:
    override = os.environ.get("HYDRA_UI_FONT_CJK" if language in CJK_FONTS else "HYDRA_UI_FONT_LATIN")
    candidates = (override,) if override else (CJK_FONTS[language] if language in CJK_FONTS else LATIN_FONTS)
    for candidate in candidates:
        path, _, index = candidate.partition("#")
        if Path(path).is_file():
            return path, int(index or 0)
    raise FontMissing(f"no font for {language}: install one of {candidates} or set HYDRA_UI_FONT_LATIN / HYDRA_UI_FONT_CJK")


class Fonts:
    def __init__(self, language: str):
        self.path, self.index = find_font(language)
        self.cache: dict[int, ImageFont.FreeTypeFont] = {}

    def get(self, size: int) -> ImageFont.FreeTypeFont:
        if size not in self.cache:
            self.cache[size] = ImageFont.truetype(self.path, size, index=self.index)
        return self.cache[size]


def wrap(text: str, font: ImageFont.FreeTypeFont, width: int) -> list[str]:
    """Greedy wrapping: a word of the scripts that have spaces stays whole, a character of Chinese or Japanese may start a line."""
    lines: list[str] = []
    current = ""
    for token in re.findall(r"[^\s⺀-￿]+|\s+|[⺀-￿]", text):
        trial = current + token
        if font.getlength(trial.rstrip()) <= width or not current.strip():
            current = trial
        else:
            lines.append(current.rstrip())
            current = token.lstrip()
    if current.strip():
        lines.append(current.rstrip())
    return lines


def fit(text: str, fonts: Fonts, width: int, height: int, base: int, minimum: int) -> tuple[int, list[str]] | None:
    """The largest size from `base` down to `minimum` at which the text, wrapped, fits the box; None when it does not fit even at the minimum."""
    for size in range(base, minimum - 1, -1):
        font = fonts.get(size)
        lines = wrap(text, font, width)
        if max(font.getlength(line) for line in lines) <= width and len(lines) * int(size * 1.2) <= height:
            return size, lines
    return None


class Renderer:
    def __init__(self, spec: dict, i18n: dict, language: str):
        self.spec, self.i18n, self.language = spec, i18n, language
        self.fonts = Fonts(language)
        self.theme = spec["theme"]
        self.minimum = spec["display"]["min_font_px"]
        self.overflows: list[str] = []
        self.spec_actions = {a["id"]: a for a in spec["actions"]}

    def t(self, key: str) -> str:
        return self.i18n["keys"][key][self.language]

    # ---------------------------------------------------------------- what the signals read as in a state
    def values(self, state: model.State) -> dict[str, tuple[str, str]]:
        """signal id -> (text, tone) with tone in ok, warn, danger, muted, plain (tools/ui_faces.py)."""
        return ui_faces.values(state, self.t)

    def colour(self, tone: str) -> tuple[str, str]:
        return ui_faces.colour(self.theme, tone)

    # ---------------------------------------------------------------- drawing
    def text_in(self, draw: ImageDraw.ImageDraw, rect: dict, text: str, base: int, fill: str, where: str, anchor: str = "centre", pad: int = GEOMETRY["text_pad_px"]) -> None:
        width, height = rect["w"] - 2 * pad, rect["h"] - 4
        found = fit(text, self.fonts, width, height, base, self.minimum)
        if found is None:
            self.overflows.append(f"{where}: {text!r} does not fit {rect['w']}x{rect['h']}")
            found = (self.minimum, wrap(text, self.fonts.get(self.minimum), width))
        size, lines = found
        font = self.fonts.get(size)
        line_height = int(size * 1.2)
        top = rect["y"] + 2 + (height - len(lines) * line_height) // 2
        for index, line in enumerate(lines):
            length = font.getlength(line)
            left = rect["x"] + pad if anchor == "left" else rect["x"] + (rect["w"] - length) / 2
            draw.text((left, top + index * line_height), line, font=font, fill=fill)

    def draw_widget(self, draw: ImageDraw.ImageDraw, widget: dict, state: model.State, values: dict[str, tuple[str, str]], active_screen: str | None) -> None:
        th, rect, kind = self.theme, widget["rect"], widget["kind"]
        box = (rect["x"], rect["y"], rect["x"] + rect["w"] - 1, rect["y"] + rect["h"] - 1)
        where = widget["id"]
        label = self.t(widget["label_key"]) if "label_key" in widget else ""
        enabled = ui_faces.action_enabled(self.spec_actions.get(widget.get("action", "")), state)
        if kind == "button":
            stop = widget.get("action") == "stop"
            fill, ink = ui_faces.button_look(widget, enabled, th)
            draw.rounded_rectangle(box, radius=GEOMETRY["button_radius_px"], fill=fill, outline=th["text_muted"] if not stop else th["stop_text"],
                                   width=GEOMETRY["stop_border_px"] if stop else GEOMETRY["border_px"])
            text = label + ("\n" + self.t("hint.hold_to_confirm") if widget.get("hold") and enabled else "")
            if widget.get("hold") and enabled:
                self.text_in(draw, {**rect, "h": rect["h"] * 2 // 3}, label, BASE_SIZE["button"], ink, where)
                self.text_in(draw, {**rect, "y": rect["y"] + rect["h"] * 2 // 3, "h": rect["h"] // 3}, self.t("hint.hold_to_confirm"), BASE_SIZE["label"], ink, where + "/hint", pad=GEOMETRY["hint_pad_px"])
            else:
                self.text_in(draw, rect, label if not text.startswith("\n") else text, BASE_SIZE["button"] if not stop else STOP_SIZE, ink, where)
        elif kind == "tab":
            selected, tab_fill, tab_ink = ui_faces.tab_look(widget, active_screen, th)
            draw.rectangle(box, fill=tab_fill, outline=th["text_muted"])
            if selected:
                draw.rectangle((rect["x"], rect["y"] + rect["h"] - GEOMETRY["tab_bar_px"], rect["x"] + rect["w"] - 1, rect["y"] + rect["h"] - 1), fill=th["warn"])
            self.text_in(draw, rect, label, BASE_SIZE["tab"], tab_ink, where)
        elif kind in ("value", "led"):
            text, fill, ink = ui_faces.value_look(widget, state, values, th, self.t)
            draw.rounded_rectangle(box, radius=GEOMETRY["box_radius_px"], fill=fill, outline=th["text_muted"])
            small = rect["h"] < GEOMETRY["small_box_px"]
            if small:
                self.text_in(draw, rect, f"{label}: {text}", BASE_SIZE["label"], ink, where, "left")
            else:
                self.text_in(draw, {**rect, "h": rect["h"] * 2 // 5, "y": rect["y"]}, label, BASE_SIZE["label"], ink, where + "/label", "left", pad=GEOMETRY["caption_pad_px"])
                self.text_in(draw, {**rect, "y": rect["y"] + rect["h"] * 2 // 5, "h": rect["h"] * 3 // 5}, text, BASE_SIZE["value"], ink, where, "left", pad=GEOMETRY["value_pad_px"])
        elif kind == "toggle":
            text, tone = values[widget["signal"]]
            draw.rounded_rectangle(box, radius=GEOMETRY["box_radius_px"], fill=th["surface"], outline=th["text_muted"])
            on = text == "ON"
            self.text_in(draw, {**rect, "w": rect["w"] - 230, "h": rect["h"] * 2 // 3}, label, BASE_SIZE["button"], th["text"], where, "left", pad=GEOMETRY["toggle_pad_px"])
            if "hint_key" in widget:
                self.text_in(draw, {**rect, "y": rect["y"] + rect["h"] * 2 // 3, "w": rect["w"] - 230, "h": rect["h"] // 3}, self.t(widget["hint_key"]), BASE_SIZE["label"], th["text_muted"], where + "/hint", "left", pad=GEOMETRY["hint_pad_px"])
            knob = (rect["x"] + rect["w"] - 130, rect["y"] + rect["h"] // 2 - 22, rect["x"] + rect["w"] - 20, rect["y"] + rect["h"] // 2 + 22)
            draw.rounded_rectangle(knob, radius=22, fill=th["warn"] if on else th["disabled"])
            cx = knob[2] - 24 if on else knob[0] + 24
            draw.ellipse((cx - 18, knob[1] + 4, cx + 18, knob[3] - 4), fill=th["text"])
            self.text_in(draw, {"x": knob[0] - 70, "y": knob[1] + 6, "w": 64, "h": 32}, text, BASE_SIZE["label"], th["text"], where + "/state", pad=0)
        elif kind == "banner":
            text, tone = values[widget["signal"]]
            fill, ink = self.colour(tone)
            draw.rounded_rectangle(box, radius=GEOMETRY["banner_radius_px"], fill=fill, outline=th["text_muted"])
            self.text_in(draw, rect, text, BASE_SIZE["banner"], ink, where, "left", pad=GEOMETRY["banner_pad_px"])
        elif kind == "list":
            draw.rounded_rectangle(box, radius=GEOMETRY["box_radius_px"], fill=th["surface"], outline=th["text_muted"])
            inset, step, height = GEOMETRY["alarm_row_inset_px"], GEOMETRY["alarm_row_step_px"], GEOMETRY["alarm_row_height_px"]
            names = [(n, model.ALARMS[n]) for n in range(len(model.ALARMS)) if state.alarms & (1 << n)]
            names.sort(key=lambda item: -item[1][1])
            if not names:
                self.text_in(draw, rect, label, BASE_SIZE["value"], th["text_muted"], where)
            for row, (number, (name, level)) in enumerate(names[:GEOMETRY["alarm_rows"]]):
                top = rect["y"] + inset + row * step
                tone = {1: "warn", 2: "danger", 3: "danger"}[level]
                fill, ink = self.colour(tone)
                tag = {1: "!", 2: "!!", 3: "X"}[level]
                draw.rounded_rectangle((rect["x"] + inset, top, rect["x"] + rect["w"] - inset - 1, top + height), radius=GEOMETRY["alarm_row_radius_px"], fill=fill)
                acked = bool(state.acked & (1 << number))
                text = f"{tag}  {self.t('alarm.' + name)}" + ("  (OK)" if acked else "")
                self.text_in(draw, {"x": rect["x"] + inset, "y": top, "w": rect["w"] - 2 * inset, "h": height}, text, BASE_SIZE["button"], ink, where + f"/row{row}", "left", pad=GEOMETRY["value_pad_px"])
        elif kind == "image":
            draw.rectangle(box, fill=th["disabled"], outline=th["text_muted"])
            if state.link == 1:
                # a stand-in for the still picture of the Jetson: a gradient, not a camera image
                for row in range(rect["h"] - 2):
                    shade = 40 + int(80 * row / max(1, rect["h"]))
                    draw.line((box[0] + 1, box[1] + 1 + row, box[2] - 1, box[1] + 1 + row), fill=(shade, shade + 10, shade + 20))
                self.text_in(draw, {**rect, "h": 40}, label, BASE_SIZE["label"], th["text"], where, "left", pad=GEOMETRY["value_pad_px"])
            else:
                draw.line((box[0], box[1], box[2], box[3]), fill=th["text_muted"], width=2)
                draw.line((box[0], box[3], box[2], box[1]), fill=th["text_muted"], width=2)
        elif kind == "text":
            self.text_in(draw, rect, label, BASE_SIZE["note"], th["text"], where, "left", pad=GEOMETRY["note_pad_px"])

    def render(self, state: model.State, screen_id: str) -> Image.Image:
        spec = self.spec
        image = Image.new("RGB", (spec["display"]["width"], spec["display"]["height"]), self.theme["background"])
        draw = ImageDraw.Draw(image)
        values = self.values(state)
        screen = next(sc for sc in spec["screens"] if sc["id"] == screen_id)
        for widget in spec["global_widgets"]:
            self.draw_widget(draw, widget, state, values, screen_id)
        needs_away = screen["needs_jetson"] and state.link != 1
        for widget in screen["widgets"]:
            if needs_away and widget["kind"] == "image":
                draw.rectangle((widget["rect"]["x"], widget["rect"]["y"], widget["rect"]["x"] + widget["rect"]["w"] - 1, widget["rect"]["y"] + widget["rect"]["h"] - 1), fill=self.theme["disabled"])
                continue
            if needs_away and widget["kind"] == "text":
                self.draw_widget(draw, {**widget, "label_key": "cam.needs_jetson"}, state, values, screen_id)
                continue
            self.draw_widget(draw, widget, state, values, screen_id)
        return image


scene_state = ui_faces.scene_state


def render_set(folder: Path, languages: tuple[str, ...], scenes: tuple[str, ...], screens: tuple[str, ...]) -> list[Path]:
    spec, i18n = ui_spec.load_spec(), ui_spec.load_i18n()
    written: list[Path] = []
    problems: list[str] = []
    folder.mkdir(parents=True, exist_ok=True)
    for language in languages:
        renderer = Renderer(spec, i18n, language)
        for scene in scenes:
            for screen in screens:
                image = renderer.render(scene_state(scene), screen)
                path = folder / f"ui_{scene}_{screen}_{language}.png"
                image.save(path, optimize=True)
                written.append(path)
        problems += [f"{language}: {line}" for line in sorted(set(renderer.overflows))]
    if problems:
        raise SystemExit(f"PROBLEM ({len(problems)}): " + "; ".join(problems[:40]))
    return written


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("folder")
    parser.add_argument("--scene", default="normal", choices=SCENES)
    parser.add_argument("--language", default="en", choices=ui_spec.LANGUAGES)
    parser.add_argument("--screen", default="dashboard", choices=model.SCREENS)
    parser.add_argument("--all", action="store_true", help="every language, every scene, every screen")
    options = parser.parse_args(argv)
    if options.all:
        paths = render_set(Path(options.folder), ui_spec.LANGUAGES, SCENES, model.SCREENS)
    else:
        paths = render_set(Path(options.folder), (options.language,), (options.scene,), (options.screen,))
    for path in paths:
        print("wrote", path)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
