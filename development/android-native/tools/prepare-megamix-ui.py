"""Export the NABLA MEGAMIX selection, battle, submonitor and results from a local HDD."""
import argparse
from importlib import import_module
from pathlib import Path
import shutil


cabinet = import_module("prepare-cabinet-afp")
textures = import_module("compile-cabinet-corrections").textures


def still(**options):
    return {"clips": {"0": {"start": 0, "frames": 1}}, "options": options}


def window(**options):
    return {"clips": {
        "in": {"start": "in", "end": "in_end"},
        "in_end": {"start": "in_end", "frames": 1, "preroll": "in"},
        "out": {"start": "out", "end": "out_end"},
    }, "options": options}


def loop(label, frames):
    return {"start": label, "frames": frames, "continuous": True}


def match(graphics, output):
    # The battle chooser lives inside the existing payment window. Its
    # curtain stays on screen while page_arena slides the new rows in.
    frame = ["tex_win_line", *cabinet.solid_keys("paseli_credit", 138, 139, 140)]
    draw = window()
    draw["clips"]["in_end"] = {**loop("in_end", 100), "preroll": "in"}
    # The outer window fades both its black curtain and page_usr. The draw
    # result enters later, on the already stationary in_end curtain.
    curtain = window(hidden_instances=["page_usr"])
    drawing = {"hidden_instances": [], "replace_instances": {"page_usr": ["page_draw", "page_draw"]}}
    curtain["clips"].update({
        "in_draw": {"start": "in", "end": "in_end", "options": drawing},
        "draw": {**loop("in_end", 100), "preroll": "in", "options": drawing},
        "out_result": {"start": "out", "end": "out_end", "options": {
            "hidden_instances": [], "replace_instances": {"page_usr": ["page_draw_result", "page_draw_result"]},
            "texture_paths": {"page_usr/text_usr": "text"},
        }},
    })
    cabinet.prepare(graphics, output, ("submonitor_bg/submonitor_bg", "submonitor", "submonitor_ja",
                                       "mode_credit", "mode_credit_ja", "matching_mode", "matching_mode_ja"), {
        "paseli_credit": {"clips": {
            "page_change": {"start": "page_change", "end": "page_change_end",
                            "options": {"include": [*frame, "6_pay_text_05"]}},
            "page_change_end": {"start": "page_change_end", "frames": 1},
            "out": {"start": "out", "frames": 80},
        }, "options": {"include": frame}},
        "page_arena": window(
            hidden_instances=["mode_usr", "flash_usr", "text_day_usr", "matching_usr",
                              *(f"cursor_{i:02d}_usr" for i in range(1, 6)),
                              *(f"fuda_{i:02d}_usr" for i in range(3, 6))],
            texture_paths={f"fuda_{i:02d}_usr/{key}_usr": f"{key}_{i}"
                           for i in (1, 2) for key in ("title", "text")}),
        "matching": {"clips": {"off": {"start": "off", "frames": 1}, "on": loop("on", 120)}},
        "cursor_02": {"clips": {
            "in": {"start": "in", "end": "loop"},
            "loop": loop("loop", 20),
            "decide_1": {"start": "decide_1", "end": "decide_1_end"},
        }},
        "matching_mode_all": window(
            hidden_instances=[f"moni_{i:02d}_usr" for i in range(4)],
            texture_paths={"text_mat_usr": "operation", "text_skip_usr": "skip"}),
        # 1800b7d65 and 1800b7e57 share this window with Arena. MEGAMIX
        # replaces page_usr with the draw and its result (1800bfbf0).
        "window_mode_voting": curtain,
        "page_draw": draw,
        "page_draw_result": {"clips": {
            "in": {"start": "in", "end": "in_end"},
            "in_end": {"start": "in_end", "frames": 1, "preroll": "in"},
        }, "options": {"texture_paths": {"text_usr": "text"}}},
        # 1801e1d94..1e1dd9 uses submonitor.bg when no wallpaper is selected.
        # The container's name does not identify the selected PNG.
        "subbg_0001": window(texture_paths={"subbg_usr": "background"}, hidden_instances=["license_usr"]),
        # Common-frame tenkey, layout 0 (1801e9f4f and 1808fa910).
        # Row four holds 0, 00 and a blank cap. Delete sits in the row below.
        "tenkey": window(
            texture_paths={f"tenkey_num/key_{cell:02d}_usr/key_num_usr": key
                           for cell, key in enumerate(("digit_7", "digit_8", "digit_9", "digit_4",
                                                      "digit_5", "digit_6", "digit_1", "digit_2",
                                                      "digit_3", "digit_0", "digit_00", "blank"))}),
        **{name: {"clips": {label: {"start": label, "frames": 1} for label in ("press", "release")},
                  "options": {"texture_paths": {"key_num_usr": "digit"}} if name == "key_tenkey_num" else {}}
           for name in ("tenkey_mini", "key_tenkey_num", "key_tenkey_delete")},
    }, {"big_2_ready"})
    textures(graphics, "mode_credit", output, ("text_match_online.png", "text_match_local.png"))
    textures(graphics, "matching_mode_ja", output, (
        "text_senkou_mat.png", "text_koukou_mat.png", "text_explanation_mat_noskip.png",
    ))
    textures(graphics, "submonitor", output, ("tenkey_num_",))


def pick_card(submonitor):
    # The two archives have the same movie and label names but different timelines.
    paths = {"mm_jk_select_usr": "jacket", "level_usr": "level"}
    if submonitor:
        paths["title_usr"] = "title"
    return {"clips": {
        "jk_select_in": {"start": "jk_select_in", "end": "jk_select_loop"},
        "jk_select_loop": loop("jk_select_loop", 20),
        "jk_select_1tap": {"start": "jk_select_1tap", "end": "jk_select_1tap_loop"},
        "jk_select_1tap_loop": loop("jk_select_1tap_loop", 20),
        "jk_select_2tap_deside": {"start": "jk_select_2tap_deside", "end": "jk_select_2tap_loop"},
        "jk_select_2tap_loop": loop("jk_select_2tap_loop", 1),
        "jk_select_exgup": {"start": "jk_select_exgup", "end": "jk_select_emp_loop"},
        "jk_select_emp_loop": {"start": "jk_select_emp_loop", "end": "emp_loop"},
        "emp_loop": loop("emp_loop", 10),
        "jk_select_up": {"start": "jk_select_up", "frames": 50},
        "jk_select_1tap_cansel_deside": {"start": "jk_select_1tap_cansel_deside", "frames": 20 if submonitor else 9},
        "jk_select_2tap_cansel_deside": {"start": "jk_select_2tap_cansel_deside", "frames": 1},
    }, "options": {"texture_paths": paths}}


def selection(graphics, output):
    # The single window places five instances of each card. The cursor and
    # INTRO/OUTRO belong to different slots, so let the caller draw each at
    # its original jk_NN_usr / track_NN_usr transform.
    focus = {state: {"start": state, "frames": 11, "continuous": True}
             for state in ("select_off", "select_on")}
    cabinet.prepare(graphics, output, ("ms_sel", "ms_sel_ja", "psd_level", "psd_num", "cmn_sys", "cmn_sys_ja"), {
        "draw_type": still(texture_paths={"text_usr": "text"}),
        "box_mix_slot": still(texture_paths={"num_usr": "count"}),
        "operation_ms_sel": {"clips": {label: {"start": label, "frames": 1}
                                       for label in ("operation_02", "operation_03")}},
        "selected": {"clips": {"loop": loop("loop", 120)}},
        "window_megamix_level_sel": window(
            hidden_instances=["start_usr", *(f"{part}_{i:02d}_usr" for part in ("track", "jk") for i in range(1, 6))],
            texture_paths={"text_info_usr": "info", "text_sousa_usr": "operation", "text_back_usr": "back"},
            texture_aliases={"megasel_zisen_top": "top", "text_megasel_yoursel": "header",
                             "glow_orange2_i_feb": "glow"}),
        "fuda_jk_mega": {"clips": focus, "options": {
            "hidden_instances": ["icon_usr"], "texture_paths": {"jk_usr": "jacket"}}},
        "fuda_track_mega": {"clips": focus, "options": {
            "hidden_instances": ["icon_usr"], "texture_paths": {"level_usr": "level", "text_usr": "title"}}},
        "fuda_start_mega": {"clips": {"0": loop(0, 120)}},
        **{f"icon_megasel_{part}{suffix}": {"clips": {"loop": loop("loop", 240)}}
           for part in ("intro", "outro") for suffix in ("", "_s")},
    }, {"jk_1580_5_s"})
    textures(graphics, "ms_sel", output, ("glow_green_i_feb.png", "megasel_tasen_top.png"))


def pad(graphics, output):
    # Keep the independent button and card timelines. page_megamix_stagemain
    # places the 1920x530 button at (0,607), with button_touch at (0,671).
    cabinet.prepare(graphics, output, ("submonitor", "submonitor_ja", "submonitor_megamix",
                                       "ver06/submonitor_megamix_ja", "psd_level"), {
        # 1801ea65d adds MEGAMIX before the existing OPTION tab in common_frame.
        "tab_megamix": {"clips": {
            "idle": {"start": 19, "frames": 1, "preroll": 0},
            "selected": {"start": 19, "frames": 1, "preroll": 0, "options": {"brightness": .5}},
        }},
        "page_megamix_stagemain": window(hidden_instances=[
            "exceed_gear_usr", "mm_select_all_usr", "bt_select_usr", "bt_mirror_usr",
        ]),
        "mm_select_all": {"clips": {
            "in": {"start": "in", "end": "loop"},
            "loop": loop("loop", 4),
            "out": {"start": "out", "end": "out_end"},
        }, "options": {"hidden_instances": [f"jacket_{i:02d}_usr" for i in range(1, 5)]}},
        "mm_jk_select": pick_card(True),
        "button": {"clips": {
            **{f"{state}_in": {"start": f"{state}_in", "end": f"{state}_loop"}
               for state in ("osenai", "oseru", "oshiteru")},
            **{f"{state}_loop": loop(f"{state}_loop", 20) for state in ("osenai", "oseru", "oshiteru")},
            **{f"oshiteru_to_{state}": {"start": f"oshiteru_to_{state}", "frames": 40}
               for state in ("osenai", "oseru")},
        }},
        "bt_select": still(texture_paths={"text_usr": "text"}),
        "bt_mirror": still(texture_paths={"text_usr": "text"}),
    }, {"jk_1580_5_s"})
    textures(graphics, "submonitor_megamix", output, ("text_mirror_",))
    textures(graphics.parent / "ver06", "submonitor_megamix_ja", output, ("text_bt_sel_",))


def results(graphics, output):
    # 1803bc09e places result_all_megamix. Each row's score mask is sought
    # separately, so use fuda_turn at the original info_turn offsets.
    digits = {"num_0_usr": "digit_0", "num_00_usr": "digit_1"}
    player = {f"{name}_usr": name for name in ("crew", "apica", "name", "force", "skill", "victory", "color")}
    cabinet.prepare(graphics, output, ("result_megamix", "psd_level", "psd_num", "cmn_sys", "cmn_sys_ja"), {
        "result_all_megamix": still(hidden_instances=["info_player_usr", "info_turn_usr", "bonus_usr"]),
        "player_left": still(texture_paths=player),
        "player_right": still(texture_paths=player),
        "fuda_turn": {"clips": {"0": {"start": 0, "frames": 539}}, "options": {
            "replace_instances": {"gauge_usr": ["bar_red", "bar_red"]},
            "texture_paths": {
                "jacket_usr": "jacket", "track_level_usr": "level", "track_title_usr": "title",
                "num_turn_usr": "turn", "you_score_usr": "you_score", "rival_score_usr": "rival_score",
                "exceed_left_usr": "exceed_left", "exceed_right_usr": "exceed_right",
                **{f"num_star_{side}_usr/{name}": f"star_{side}_{digit}"
                   for side in ("left", "right") for digit, name in enumerate(digits)},
            },
        }},
        "bar_red": {"clips": {"min": {"start": "min", "frames": 539}}},
        "num_star_all": still(texture_paths=digits),
        "num_star_turn": still(texture_paths=digits),
        "bonus_fuda": still(texture_paths={"bonus_num_usr": "amount", "bonus_text_usr": "text"}),
        "operation_result": {"clips": {"operation_03": {"start": "operation_03", "frames": 1}}},
    }, {"ap_all_floor", "force_playdate_s", "jk_1580_5_ss", "psd_crew_0012", "skill_panel"})
    textures(graphics, "result_megamix", output, (
        "tex_win_mres", "tex_lose_mmres", "tex_draw_mmres", "color_bg_", "icon_ex_lv", "bonus_unit_",
    ))


def hud(graphics, output):
    paths = {"hud_speed_usr/bpm_usr": "bpm", "hud_speed_usr/hispeed_usr": "speed"}
    for side in ("left", "right"):
        paths.update({f"player_{side[0]}_usr/{name}_usr": f"{side}_{key}" for name, key in (
            ("playername", "name"), ("crew", "crew"), ("apica", "apica"), ("volfoce", "force"),
        )})
    star_paths = {"turn_usr": "turn", "starflame_r_usr": "right_star",
                  **{f"star_{side[0]}_usr/star_{side[0]}_{'0' * (digit + 1)}_usr": f"{side}_{digit}"
                     for side in ("left", "right") for digit in range(2)}}
    # Both banks of hexagons in the original lower movie are blue. The
    # cabinet swaps the entire nested sprite for red, preserving its camera,
    # mask, blur and mirrored transform (180378de4..180378f8b).
    def exceed_clips(period):
        return {
            "exg_ef_in": {"start": "exg_ef_in", "end": "exg_ef_loop"},
            "exg_ef_loop": {**loop("exg_ef_loop", period), "preroll": "exg_ef_in"},
            "exg_ef_out": {"start": "exg_ef_out", "end": "exg_ef_out_end"},
        }

    # 18041608f loads the non-BPL HUD. The game controls these nested
    # timelines independently of the intro and updates their frame on demand.
    cabinet.prepare(graphics, output, ("hantei", "game_megamix", "ver06/game_megamix_ja", "psd_level", "psd_num"), {
        # 180417306 loads this separate ver07/hantei movie at depth above the HUD.
        "finish": {"clips": {
            "in": {"start": "in", "end": "loop"},
            "loop": {"start": "loop", "end": "loop_end", "continuous": True},
        }},
        "megamix_main": {"clips": {
            "megamix_in": {"start": "megamix_in", "end": "end_hud_in"},
            "end_hud_in": {"start": "end_hud_in", "end": "megamix_loop"},
            "megamix_loop": loop("megamix_loop", 190),
        }, "options": {
            "hidden_instances": ["hud_scoredif_usr", "hispeed_usr", "mirror_usr", "egauge_usr", "set_user",
                                 "mm_star_usr", "mm_score_usr", "pace_usr", "eg_eff_usr", "eg_level_usr",
                                 "mm_time_usr", "hud_track_usr",
                                 "rank_usr", "logo_usr", "ef_main_exg_on_usr", "score_mine_usr", "score_rival_usr"],
            "replace_instances": {"player_r_usr/topbase_usr": ["topbase_red", "topbase_red"]},
            "texture_paths": paths,
        }},
        # 180378857..180378942 seeks the depth-10 mask up to music_end.
        # Keep the title at depth 11 so it stays over the moving strip.
        "mm_time": {"clips": {"music_start": {"start": "music_start", "frames": 617}}},
        "hud_track_base": still(texture_paths={"title_usr": "title", "level_usr": "level"}),
        "topbase_red": still(),
        "score_vs": {"clips": {"0": {"start": 0, "frames": 1081}}, "options": {
            "hidden_instances": ["eg_eff_usr"],
            "texture_paths": {"score_bar_usr/num_usr": "diff",
                              "score_bar_usr/vsgauge_l_usr/color_usr": "left",
                              "score_bar_usr/vsgauge_r_usr/color_usr": "right"},
        }},
        # score_vs is at depth 15. Both numeric strips belong above it (16 and 17).
        **{f"score_{score}": still(
            hidden_instances=["pace_usr"],
            texture_paths={f"score_{'0' * (digit + 1)}_usr": f"{side}_score_{digit}" for digit in range(8)},
        ) for side, score in (("left", "mine"), ("right", "rival"))},
        **{f"pace_{side}_{status}": window()
           for side in ("left", "right") for status in ("uc", "puc", "spuc")},
        "mm_star": {"clips": {
            "star_in": {"start": "star_in", "end": "star_loop"},
            "star_loop": loop("star_loop", 20),
            "addstar": {"start": "addstar", "frames": 105},
            "addstar_no": {"start": "addstar_no", "frames": 100},
        }, "options": {"texture_paths": star_paths}},
        "mm_jaket_now": {"clips": {
            **{f"jk_in_{side}": {"start": f"jk_in_{side}", "end": f"{side}_loop"} for side in ("left", "right")},
            **{f"{side}_loop": loop(f"{side}_loop", 10) for side in ("left", "right", "center")},
            "left_to_center": {"start": "left_to_center", "frames": 120},
            "right_to_center": {"start": "right_to_center", "end": "center_loop"},
            "center_out": {"start": "center_out", "end": "center_out_end"},
        }, "options": {
            "hidden_instances": ["sel_hidari_usr", "sel_migi_usr"],
            "texture_paths": {"mm_jk_now_usr": "jacket", "level_usr": "level",
                              "select_user_usr": "select", "mm_select_usr": "frame"},
        }},
        # 18036fab6 replaces the static diagonals. Only the side whose song
        # slides to center starts its own in/out animation (18037003d/37019d).
        "tex_select_your": window(),
        "sel_rival": window(),
        "mm_select": {"clips": {
            "select_in": {"start": "select_in", "end": "noselect_loop"},
            "noselect_loop": loop("noselect_loop", 20),
            "select_deside": {"start": "select_deside", "end": "select_loop"},
            "select_loop": loop("select_loop", 10),
            "select_out": {"start": "select_out", "end": "select_out_end"},
        }, "options": {"hidden_instances": [f"mm_jk{i:02d}_usr" for i in range(1, 5)]}},
        "mm_jk_select": pick_card(False),
        "mm_side": {"clips": {
            "point_in": {"start": "point_in", "end": "point_loop"},
            "point_loop": loop("point_loop", 10),
            "add_in": {"start": "add_in", "end": "out"},
            "out": {"start": "out", "end": "point_end"},
        }, "options": {
            "hidden_instances": ["num_left_usr", "num_right_usr", "eff_left_usr", "eff_right_usr"],
            "texture_paths": {"turn_usr": "turn", "text_next": "next"},
        }},
        **{f"mm_side_{side}": {"clips": {
            "point_in": {"start": "point_in", "end": "point_loop"},
            "point_loop": loop("point_loop", 10),
            "add_in": {"start": "add_in", "end": "add_in_loop"},
            "add_in_loop": loop("add_in_loop", 10),
            "add_in_non": {"start": "add_in_non", "end": "add_in_non_loop"},
            "add_in_non_loop": loop("add_in_non_loop", 10),
        }, "options": {
            "hidden_instances": [f"{name}{digit}_usr" for name in ("point", "add") for digit in ("", "_01", "_10")],
            "texture_paths": {"base_usr": "base", "eg_num_usr": "bonus"},
        }} for side in ("left", "right")},
        "lot_turn": window(texture_paths={"text_usr": "text", "color_usr": "color"}),
        "ex_gauge": {"clips": {
            "fill": {"start": 0, "frames": 241},
            **{f"lv{i}": {"start": i * 80, "preroll": 0, "frames": 1} for i in range(4)},
        }, "options": {"hidden_instances": ["egauge_pika_usr", "egauge_pika_on_usr", "gauge_eglv_usr"]}},
        "gauge_eglv": {"clips": {
            **{f"lv{i}_in": {"start": f"lv{i}_in", "end": f"lv{i}_loop"} for i in range(1, 4)},
            **{f"lv{i}_loop": loop(f"lv{i}_loop", 15) for i in range(1, 4)},
            **{f"lv{i}_out": {"start": f"lv{i}_out", "end": f"lv{i}_out_end"} for i in range(1, 4)},
        }},
        "egauge_pika": {"clips": {
            **{f"lv{i}_in": {"start": f"lv{i}_in", "end": f"lv{i}_loop"} for i in range(1, 4)},
            **{f"lv{i}_loop": loop(f"lv{i}_loop", 20) for i in range(1, 4)},
        }},
        "set_exgear": {"clips": {
            "set_in": {"start": "set_in", "end": "set_loop"},
            "set_loop": loop("set_loop", 20),
            "set_out": {"start": "set_out", "end": "set_end"},
        }},
        **{f"eg_top_lv_{side}": window(texture_paths={"level_usr": "level"}) for side in ("left", "right")},
        "ef_exg_on_main": {"clips": exceed_clips(20)},
        "activ_red": {"clips": {}},
        **{f"ef_exg_on_sita{suffix}": {
            "source": "ef_exg_on_sita", "clips": exceed_clips(180),
            "options": {"replace_instances": {
                f"ef_exg_on_usr/ef_exg_{side}_usr": ["activ_red", "activ_red"] for side in red
            }},
        } for suffix, red in (("", ""), ("_red", "lr"), ("_both", "r"))},
        "ef_exg_on_ue": {"clips": exceed_clips(10), "options": {
            "texture_paths": {"exg_activ_l_usr/lv_hdiari_usr": "left_level",
                              "exg_activ_r_usr/lv_migi_usr": "right_level"},
        }},
    }, {"ap_all_floor", "force_playdate_s", "psd_crew_0003", "psd_crew_o_0008", "title_supporter",
        "jk_1580_5_s", "side_eg_lv3_failed"})
    textures(graphics, "psd_num", output, ("num_mmpoint_", "num_mmscore_"))
    textures(graphics, "game_megamix", output, (
        "icon_eg_lv", "frame_jaket_", "text_yoursel.png", "text_rivalsel.png", "text_next_",
        "score_yourstar_", "score_rivalstar_", "side_eg_lv", "frame_star_red.png", "box_team_red.png",
        "gauge_blue.png", "gauge_red.png", "f_lv",
    ))
    textures(graphics.parent / "ver06", "game_megamix_ja", output, ("text_your_",))


def background(graphics, output):
    # 180493b44, background 85. StageScene drives this switch with GEAR.
    scene = {"movies": [{"slot": 0, "name": "bg_all", "label": "normal_loop", "priority": 64}],
             "events": {}, "gauge": {"normal": "exgear_out", "clear": "exgear"}}

    def publish(member, dest):
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(member.read_bytes())

    with import_module("stage-ifs-index").StageIfsIndex(graphics.parents[1], output, output, ()) as index:
        archive = index.tree(graphics.parent / "game_bg/gmbg_megamix.ifs")
        import_module("prepare-original-afp").prepare(archive, output, scene, publish=publish)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("graphics", type=Path, help="Original graphics/ver07 directory")
    parser.add_argument("assets", type=Path, help="Android src/main/assets directory")
    args = parser.parse_args()
    output = args.assets / "megamix"
    match(args.graphics, output / "match")
    selection(args.graphics, output / "select")
    pad(args.graphics, output / "pad")
    hud(args.graphics, output / "hud")
    results(args.graphics, output / "result")
    background(args.graphics, output / "background")
    shutil.copyfile(args.graphics.parent / "crew_icon/psd_crew_cpu.png", output / "psd_crew_cpu.png")
    jacket = args.assets / "music/megamix/jk_megamix_b.png"
    jacket.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(args.graphics.parent / jacket.name, jacket)


if __name__ == "__main__":
    main()
