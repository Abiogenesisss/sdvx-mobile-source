"""Export the NABLA 4-seat ARENA movies alongside the common battle assets."""
import argparse
from importlib import import_module
from pathlib import Path


battle = import_module("prepare-megamix-ui")
prepare = battle.cabinet.prepare
textures = battle.textures
window, still, loop = battle.window, battle.still, battle.loop


def match(graphics, output):
    selection = window(hidden_instances=["mode_sel_usr"])
    choice = {}
    for rule in ("point", "score"):
        choice["loop_" + rule] = loop("loop_" + rule, 50)
        choice["decide_" + rule] = {"start": "decide_" + rule, "end": "decide_" + rule + "_end"}
    voting = window(hidden_instances=["page_usr"])
    page = {"hidden_instances": [], "replace_instances": {"page_usr": ["page_voting", "page_voting"]}}
    voting["clips"].update({
        "in_vote": {"start": "in", "end": "in_end", "options": page},
        "vote": {**loop("in_end", 100), "preroll": "in", "options": page},
        "out_result": {"start": "out", "end": "out_end", "options": {
            "hidden_instances": [], "replace_instances": {"page_usr": ["page_voting_result", "page_voting_result"]},
            "texture_paths": {"page_usr/mode_usr": "mode"},
        }},
    })
    prepare(graphics, output, ("mode_credit", "mode_credit_ja", "matching_mode", "matching_mode_ja"), {
        "window_mode_sel": selection,
        "mode_sel": {"clips": choice},
        "window_mode_voting": voting,
        "page_voting": window(),
        "page_voting_result": {"clips": {
            "in": {"start": "in", "end": "in_end"},
            "in_end": {"start": "in_end", "frames": 1, "preroll": "in"},
        }, "options": {"texture_paths": {"mode_usr": "mode"}}},
    })
    textures(graphics, "mode_credit", output, ("text_match_ult.png",))
    textures(graphics, "mode_credit_ja", output, ("fuda_mode_vote.png",))
    textures(graphics, "matching_mode_ja", output, ("text_mode_point.png", "text_mode_score.png"))
    textures(graphics, "ms_sel_ja", output, ("text_level_select.png",))


def hud(graphics, output):
    prepare(graphics, output, ("gauge",), {
        "gauge_effective_rival": {"clips": {"0_per": {"start": "0_per", "frames": 321}},
                                  "options": {"hidden_instances": ["percent_usr"]}},
    })
    textures(graphics, "play_data", output, ("ranking_no_",))


def results(graphics, output):
    bindings = {"title_usr": "title", "round_usr": "round"}
    for row in range(1, 5):
        bindings[f"player_{row:02d}_usr"] = f"player_{row}"
    # The four nested monitors receive different nameplates, scores and
    # arrows. They enter in the order authored by result_all_arena.
    prepare(graphics, output, ("psd_num", "play_data", "play_data_ja", "result", "result_ja"), {
        "result_all_arena": {"clips": {
            "in": {"start": "in", "end": "loop"},
            "loop": {**loop("loop", 120), "preroll": "in"},
        }, "options": {"texture_paths": bindings, "hidden_instances": ["switch_result_type_usr"]}},
        "big_3_result": still(include=["bg_arenafuda", "bg_arenafudascore", "nameplate", "level_yoko",
                                        "arena_totalresult_icon_3rd", "arena_arrow_down", "txt_your_ranking"],
                              texture_paths={"nameplate_usr": "nameplate", "level_usr": "level",
                                             "ranking_num_usr": "rank", "ranking_arrow_usr": "arrow",
                                             "your_ranking_usr": "mine"}),
        **{key: still(hidden_instances=["diff_usr", "num_usr"],
                      texture_paths={f"score_main_usr/{10 ** digit:0{places}d}_usr": f"digit_{digit}"
                                     for digit in range(places)})
           for key, places in (("arena_score", 8), ("arena_score_ex", 5))},
        "score_diff": still(hidden_instances=["num_usr"]),
        **{key: {"clips": {"loop": loop("loop", 120)}} for key in ("star_new", "star_old")},
        **{key: {"clips": {
            "in": {"start": "in", "end": "info_in"},
            "info_in": {"start": "info_in", "end": "loop", "preroll": "in"},
            "loop": {"start": "loop", "end": "out", "preroll": "in", "continuous": True},
            "out": {"start": "out", "end": "out_end", "preroll": "loop"},
        }, "options": {
            "hidden_instances": ["win_status_usr", "achievement_usr", "player_name_usr"],
            "texture_paths": {"apica_usr": "appeal", "crew_usr": "crew", "arena_num_usr": "rank"},
        }} for key in ("arena_totalresult_win", "arena_totalresult_lose")},
    }, {"big_3_result", "arenaicon_25_u1", "tradz", "title_supporter", "level_yoko", "nameplate",
        "ap_all_champ", "psd_crew_0007"})
    textures(graphics, "result_ja", output, ("txt_title_final.png", "txt_title_midterm.png"))
    textures(graphics, "result", output, ("arena_round", "arena_arrow_", "arena_totalresult_icon_", "txt_your_ranking.png"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("graphics", type=Path, help="Original graphics/ver07 directory")
    parser.add_argument("assets", type=Path, help="Android src/main/assets directory")
    args = parser.parse_args()
    match(args.graphics, args.assets / "arena/match")
    hud(args.graphics, args.assets / "arena/hud")
    results(args.graphics, args.assets / "arena/result")
