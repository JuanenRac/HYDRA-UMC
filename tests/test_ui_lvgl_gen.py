# =============================================================================
# HYDRA-UMC - tests/test_ui_lvgl_gen.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The LVGL screens of the interface of the H757 (tools/ui_lvgl_gen.py, src/ui_h757/core/ui_lvgl.c): the generated files are what the data says, the file of measures is read
exactly and its limits are held, the reference rendering and the screens read the same measures, the C code reads every signal the view-model computes, the unit is inside its
switch and calls no board driver, both runners and the docs know the C test. The objects and the faces themselves are tested in C (tests/test_ui_lvgl.c).
Evidence: simulator."""
import copy
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ui_faces as faces  # noqa: E402
import ui_gen  # noqa: E402
import ui_lvgl_gen as gen  # noqa: E402
import ui_model as model  # noqa: E402
import ui_spec  # noqa: E402

try:
    import ui_render as render
except ImportError:  # no Pillow
    render = None


def read(path: str) -> str:
    return (ROOT / path).read_bytes().decode("utf-8").replace("\r\n", "\n")


SPEC = ui_spec.load_spec()
I18N = ui_spec.load_i18n()
CFG = gen.load_config()
C_UNIT = read("src/ui_h757/core/ui_lvgl.c")
C_HEADER = read("src/ui_h757/core/ui_lvgl.h")
C_GENERATED = read("src/ui_h757/core/ui_lvgl_screens.c")


class Generated(unittest.TestCase):
    def test_the_generated_files_are_what_the_data_says(self):
        for name in ("ui_lvgl_config.h", "ui_lvgl_screens.c"):
            path = ROOT / "src" / "ui_h757" / "core" / name
            self.assertEqual(read(f"src/ui_h757/core/{name}"), ui_gen.outputs()[path], name)
        path = ROOT / "src" / "ui_h757" / "test" / "ui_lvgl_vectors.h"
        self.assertEqual(read("src/ui_h757/test/ui_lvgl_vectors.h"), ui_gen.outputs()[path])
        self.assertEqual(ui_gen.main(["--check"]), 0)

    def test_every_widget_of_the_spec_is_made_once_in_order(self):
        calls = re.findall(r"UiLvgl_Make\(ui, (\d+)u, ([^,]+), UI_WK_([A-Z]+), .*?/\* ([a-z0-9_]+) \*/", C_GENERATED)
        widgets = gen.flat_widgets(SPEC)
        self.assertEqual(len(calls), len(widgets))
        self.assertEqual(len(widgets), int(re.search(r"#define UI_WIDGET_TOTAL (\d+)", read("src/ui_h757/core/ui_screens.h")).group(1)))
        for index, (call, (widget, owner)) in enumerate(zip(calls, widgets, strict=True)):
            slot, parent, kind, name = call
            self.assertEqual((int(slot), kind.lower(), name), (index, widget["kind"], widget["id"]))
            self.assertEqual(parent, "ui->root" if owner == gen.GLOBAL_SCREEN else f"ui->screen_box[{owner}]")

    def test_every_screen_has_its_box_before_any_widget(self):
        boxes = [m.start() for m in re.finditer(r"UiLvgl_Container\(ui, \d+u\)", C_GENERATED)]
        self.assertEqual(len(boxes), len(SPEC["screens"]))
        self.assertLess(max(boxes), C_GENERATED.index("UiLvgl_Make("))

    def test_the_tables_of_the_view_model_follow_its_order(self):
        for table, names in (("uilv_mode_text", model.MODES), ("uilv_banner_text", model.BANNERS), ("uilv_alarm_text", [n for n, _ in model.ALARMS]), ("uilv_zone_text", model.ZONE_LEVELS)):
            body = re.search(rf"{table}\[[A-Z_]+\] = \{{([^}}]*)\}}", C_GENERATED).group(1)
            prefix = {"uilv_mode_text": "UI_T_MODE_", "uilv_banner_text": "UI_T_BANNER_", "uilv_alarm_text": "UI_T_ALARM_", "uilv_zone_text": "UI_T_LEVEL_"}[table]
            self.assertEqual([item.strip() for item in body.split(",")], [prefix + gen.ident(name) for name in names], table)
        self.assertEqual(re.search(r"uilv_alarm_level\[[A-Z_]+\] = \{([^}]*)\}", C_GENERATED).group(1).split(", "), [str(level) for _, level in model.ALARMS])

    def test_the_vectors_cover_every_scene_language_and_kind_the_c_test_reads(self):
        text = read("src/ui_h757/test/ui_lvgl_vectors.h")
        rows = re.findall(r"\{(\d+), (\d+), (\d+), (\d+), \"", text)
        self.assertEqual(len(rows), int(re.search(r"#define UILV_VEC_ROW_COUNT (\d+)", text).group(1)))
        self.assertEqual({int(r[0]) for r in rows}, set(range(len(faces.SCENES))))
        self.assertEqual({int(r[1]) for r in rows}, {ui_spec.LANGUAGES.index(lang) for lang in gen.VECTOR_LANGUAGES})
        self.assertEqual({int(r[2]) for r in rows}, set(range(len(model.SCREENS))))
        kinds = {w["kind"] for w, _ in gen.flat_widgets(SPEC)}
        covered = {gen.flat_widgets(SPEC)[int(r[3])][0]["kind"] for r in rows}
        self.assertEqual(covered, kinds - {"list", "image"})
        for scene in faces.SCENES:
            self.assertIn(f'"{scene}"', text)

    def test_the_faces_say_what_the_reference_says(self):
        theme = SPEC["theme"]
        en = lambda key: I18N["keys"][key]["en"]  # noqa: E731
        stopped = faces.scene_state("stopped")
        vals = faces.values(stopped, en)
        banner = next(w for w, _ in gen.flat_widgets(SPEC) if w["kind"] == "banner")
        text, fill, ink = gen.expected_face(banner, gen.GLOBAL_SCREEN, stopped, vals, theme, en, 0, SPEC, CFG)
        self.assertEqual((text, fill, ink), (en("banner.stopped"), gen.hex_colour(theme["danger"]), gen.hex_colour(theme["danger_text"])))
        stop = next(w for w, _ in gen.flat_widgets(SPEC) if w.get("action") == "stop")
        self.assertEqual(gen.expected_face(stop, gen.GLOBAL_SCREEN, stopped, vals, theme, en, 0, SPEC, CFG), (en("stop.label"), gen.hex_colour(theme["stop"]), gen.hex_colour(theme["stop_text"])))
        normal = faces.scene_state("normal")
        vals = faces.values(normal, en)
        release = next(w for w, _ in gen.flat_widgets(SPEC) if w.get("action") == "release")
        self.assertEqual(gen.expected_face(release, 1, normal, vals, theme, en, 1, SPEC, CFG)[1], gen.hex_colour(theme["disabled"]))
        tab = next(w for w, _ in gen.flat_widgets(SPEC) if w["id"] == "tab_control")
        self.assertEqual(gen.expected_face(tab, gen.GLOBAL_SCREEN, normal, vals, theme, en, 1, SPEC, CFG)[1], gen.hex_colour(theme["surface"]))
        self.assertEqual(gen.expected_face(tab, gen.GLOBAL_SCREEN, normal, vals, theme, en, 0, SPEC, CFG)[1], gen.hex_colour(theme["background"]))
        away = faces.scene_state("degraded")
        note = next(w for w, _ in gen.flat_widgets(SPEC) if w["kind"] == "text" and w["id"] == "cam_note")
        self.assertEqual(gen.expected_face(note, 2, away, faces.values(away, en), theme, en, 2, SPEC, CFG)[0], en("cam.needs_jetson"))
        self.assertIsNone(gen.expected_face(next(w for w, _ in gen.flat_widgets(SPEC) if w["kind"] == "list"), 6, normal, vals, theme, en, 6, SPEC, CFG))

    def test_a_scene_replayed_from_its_events_is_the_scene_the_reference_draws(self):
        for scene in faces.SCENES:
            state = faces.scene_state(scene)
            self.assertEqual(faces.scene_events(scene)[0], faces.SCENE_START)
            self.assertEqual(state.cfg["operator_pin_enabled"], 1 if scene == "locked" else 0)
        with self.assertRaises(ValueError):
            faces.scene_state("nowhere")
        self.assertEqual(faces.scene_state("stopped").latched, True)
        self.assertEqual(faces.scene_state("listen_only").listen_only, True)
        self.assertEqual(faces.scene_state("degraded").link, 2)
        self.assertEqual(faces.scene_state("normal").link, 1)


class Measures(unittest.TestCase):
    def test_the_file_is_read_exactly(self):
        self.assertEqual(set(CFG["layout"]), set(gen.LAYOUT_KEYS))
        self.assertEqual(set(CFG["fonts"]), set(gen.FONT_KEYS))
        self.assertEqual(CFG["layout"]["alarm_rows"], 7)

    def test_a_file_with_a_missing_wrong_or_far_off_value_is_refused(self):
        base = read("config/ui_lvgl.cfg")
        for old, new in (
            ("alarm_rows = 7\n", ""),
            ("alarm_rows = 7\n", "alarm_rows = seven\n"),
            ("alarm_rows = 7\n", "alarm_rows = 11\n"),
            ("alarm_rows = 7\n", "alarm_rows = 0\n"),
            ("label = 20\n", "label = 4\n"),
            ("label = 20\n", "label = 20\nextra = 3\n"),
            ("border_px = 1\n", "border_px = 500\n"),
            ("[fonts]", "[fonty]"),
        ):
            with tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / "ui_lvgl.cfg"
                path.write_text(base.replace(old, new, 1), encoding="utf-8")
                with self.assertRaises(gen.LvglConfigError, msg=new):
                    gen.load_config(path)
        with self.assertRaises(gen.LvglConfigError):
            gen.load_config(Path(tempfile.gettempdir()) / "no_such_ui_lvgl.cfg")

    def test_the_reference_rendering_draws_with_the_same_measures(self):
        if render is None:
            self.skipTest("Pillow is missing: the CI of the interface has it")
        self.assertEqual(render.GEOMETRY, CFG["layout"])
        self.assertEqual(render.STOP_SIZE, CFG["fonts"]["stop"])
        self.assertEqual(render.BASE_SIZE, {key: value for key, value in CFG["fonts"].items() if key != "stop"})

    def test_the_fonts_are_the_roles_of_the_c_side_in_the_same_order(self):
        roles = re.findall(r"UILV_FONT_([A-Z]+)", re.search(r"typedef enum \{(.*?)\} UiLvglFont;", C_HEADER, re.S).group(1))
        self.assertEqual([r.lower() for r in roles if r != "COUNT"], list(gen.FONT_KEYS))

    def test_the_tones_are_the_ones_of_the_reference_in_the_same_order(self):
        header = read("src/ui_h757/core/ui_lvgl_config.h")
        found = re.findall(r"UILV_TONE_([A-Z]+) = (\d+)", header)
        self.assertEqual([(name.lower(), int(value)) for name, value in found if name != "COUNT"], list(enumerate_pairs(faces.TONES)))
        self.assertEqual(re.findall(r"UILV_TM_([A-Z]+) = (\d)", header), [(m.upper(), str(i)) for i, m in enumerate(gen.TONE_MODES)])

    def test_the_text_buffer_holds_the_longest_text_twice(self):
        longest = max(len(entry[lang].encode("utf-8")) for entry in I18N["keys"].values() for lang in ui_spec.LANGUAGES)
        size = int(re.search(r"UILV_TEXT_MAX = (\d+)", read("src/ui_h757/core/ui_lvgl_config.h")).group(1))
        self.assertGreaterEqual(size, 2 * longest + 40)
        self.assertEqual(size % 16, 0)


def enumerate_pairs(names):
    return [(name, index) for index, name in enumerate(names)]


class SpecChecks(unittest.TestCase):
    def test_the_spec_passes(self):
        gen.check_spec(SPEC)

    def test_what_the_c_side_relies_on_is_held(self):
        broken = copy.deepcopy(SPEC)
        broken["screens"].reverse()
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)
        broken = copy.deepcopy(SPEC)
        broken["actions"][0], broken["actions"][1] = broken["actions"][1], broken["actions"][0]
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)
        broken = copy.deepcopy(SPEC)
        names = [a["id"] for a in broken["actions"]]
        first = names.index("nav_dashboard")
        broken["actions"][first], broken["actions"][first + 1] = broken["actions"][first + 1], broken["actions"][first]
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)
        broken = copy.deepcopy(SPEC)
        broken["screens"][0]["widgets"].append(copy.deepcopy(next(w for s in SPEC["screens"] for w in s["widgets"] if w["kind"] == "list")))
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)
        broken = copy.deepcopy(SPEC)
        broken["screens"][0]["widgets"].append(copy.deepcopy(next(w for s in SPEC["screens"] for w in s["widgets"] if w["kind"] == "image")))
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)
        broken = copy.deepcopy(SPEC)
        del broken["global_widgets"][0]["signal"]
        with self.assertRaises(gen.LvglConfigError):
            gen.check_spec(broken)

    def test_every_touch_target_is_at_least_the_size_of_the_spec(self):
        minimum = SPEC["display"]["min_touch_px"]
        for widget, _ in gen.flat_widgets(SPEC):
            if widget["kind"] in ("button", "tab") and widget.get("action"):
                self.assertGreaterEqual(min(widget["rect"]["w"], widget["rect"]["h"]), minimum, widget["id"])
        stop = next(w for w, _ in gen.flat_widgets(SPEC) if w.get("action") == "stop")
        self.assertGreaterEqual((stop["rect"]["w"], stop["rect"]["h"]), tuple(SPEC["display"]["stop_min_px"]))


class Faces(unittest.TestCase):
    def test_the_tone_a_value_takes_depends_on_what_it_is(self):
        by_id = {w["id"]: w for w, _ in gen.flat_widgets(SPEC)}
        self.assertEqual(faces.tone_mode(by_id["status_mode"]), "any")
        self.assertEqual(faces.tone_mode(by_id["status_jetson"]), "any")
        self.assertEqual(faces.tone_mode(by_id["dash_mode"]), "alert")
        self.assertEqual(faces.tone_mode(by_id["dash_alarms"]), "alert")
        self.assertEqual(faces.tone_mode(by_id["dash_uptime"]), "none")
        self.assertEqual(faces.tone_mode(by_id["tab_control"]), "none")

    def test_a_value_in_a_muted_tone_is_plain_unless_it_is_a_status_or_a_led(self):
        theme = SPEC["theme"]
        away = faces.scene_state("degraded")
        vals = faces.values(away, lambda key: I18N["keys"][key]["en"])
        by_id = {w["id"]: w for w, _ in gen.flat_widgets(SPEC)}
        self.assertEqual(faces.value_look(by_id["dash_safety"], away, vals, theme, lambda k: I18N["keys"][k]["en"])[1:], (theme["surface"], theme["text"]))
        self.assertEqual(faces.value_look(by_id["sys_jetson"], away, vals, theme, lambda k: I18N["keys"][k]["en"])[1:], (theme["danger"], theme["danger_text"]))

    def test_every_signal_has_a_reading_in_the_reference(self):
        vals = faces.values(faces.scene_state("normal"), lambda key: key)
        self.assertEqual(set(vals), {s["id"] for s in SPEC["signals"]})


class CSide(unittest.TestCase):
    def test_the_c_code_reads_every_signal_the_view_model_computes(self):
        reads = C_UNIT[C_UNIT.index("void UiLvgl_Read"): C_UNIT.index("/* the text of a value or a led")]
        cases = set(re.findall(r"case UI_SIG_([A-Z0-9_]+):", reads))
        for signal in faces.DERIVED:
            self.assertIn(gen.ident(signal), cases, signal)
        others = {s["id"] for s in SPEC["signals"]} - set(faces.DERIVED)
        self.assertEqual(others, set(faces.READINGS) | {"ui.alarm_list", "jetson.camera_snapshot"})
        self.assertEqual(set(faces.JETSON_READINGS), {s["id"] for s in SPEC["signals"] if s["needs_jetson"] and s["id"] in faces.READINGS})

    def test_the_switch_ships_off_and_the_units_are_inside_it(self):
        self.assertIn("#define HYDRA_UI_LVGL_SCREENS 0", C_HEADER)
        for text in (C_UNIT, C_GENERATED):
            self.assertEqual(text.count("#if HYDRA_UI_LVGL_SCREENS"), 1)
            self.assertTrue(text.rstrip().endswith("#endif /* HYDRA_UI_LVGL_SCREENS */"))
        self.assertTrue(C_HEADER.rstrip().endswith("#endif /* UI_LVGL_H */"))

    def test_the_screens_call_no_board_driver_and_never_send_the_stop_themselves(self):
        included = set(re.findall(r'#include [<"]([A-Za-z0-9_.]+)[>"]', C_UNIT + C_HEADER + C_GENERATED))
        self.assertEqual(included, {"ui_lvgl.h", "string.h", "stddef.h", "stdint.h", "lvgl_double.h", "lvgl.h", "ui_core.h", "ui_lvgl_config.h", "ui_screens.h"})
        for banned in ("malloc", "free(", "ui_runtime", "send_stop", "HAL_", "stm32h7xx", "while (1", "for (;;)"):
            self.assertNotIn(banned, C_UNIT + C_GENERATED)

    def test_a_failed_creation_is_reported_and_leaves_the_screens_not_ready(self):
        build = C_UNIT[C_UNIT.index("int UiLvgl_Build"): C_UNIT.index("/* ---- what changed ---- */")]
        self.assertIn("return UILV_E_CREATE", build)
        self.assertLess(build.index("return UILV_E_CREATE;\n    lv_screen_load"), build.index("ui->ready = 1u"))
        self.assertIn("ui->ready == 0u", C_UNIT[C_UNIT.index("void UiLvgl_Apply"):])

    def test_the_runners_the_floor_file_and_the_docs_know_the_test(self):
        host, build = read("tools/host_tests.py"), read("tools/build_firmware.py")
        for token in ("tests/test_ui_lvgl.c", "ui_screens_library", "ui_lvgl_screens.c", "HYDRA_UI_LVGL_SCREENS=1"):
            self.assertIn(token, host)
        for token in ("test_ui_lvgl", "ui_lvgl_screens.c", "-DHYDRA_UI_LVGL_SCREENS=1", "ui_lvgl host logic tests passed"):
            self.assertIn(token, build)
        switches = read("docs/FIRMWARE_SWITCHES.md")
        row = next(line for line in switches.split("\n") if line.startswith("| `HYDRA_UI_LVGL_SCREENS`"))
        number = int(row.rstrip(" |").rsplit("|", 1)[1])
        self.assertRegex(read("docs/BENCH_TESTS.md"), rf"(?m)^\| {number} \|")
        self.assertIn("HYDRA_UI_LVGL_SCREENS", read("docs/UI_STACK_H757.md"))

    def test_the_double_declares_only_what_the_screens_call(self):
        double = read("tests/stubs/ui_screens_library/lvgl_double.h")
        called = set(re.findall(r"\b(lv_[a-z_0-9]+)\(", C_UNIT))
        declared = set(re.findall(r"\b(lv_[a-z_0-9]+)\(", double))
        self.assertEqual(called - declared, set())
        self.assertEqual(declared - called, set())


if __name__ == "__main__":
    unittest.main()
