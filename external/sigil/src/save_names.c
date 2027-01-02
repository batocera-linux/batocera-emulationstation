// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* Each row pairs a product code read from the disc header in a dump with a
 * save name that a real save of that disc carries (tests/fixtures/saves) or
 * that scripts/scan_save_names.py found the disc's code writing: a Saturn
 * name copied into the BupDir that reaches BUP_Write, a Sega CD name in the
 * file info that reaches BRMWRITE. The scan reads the Redump disc named in
 * the row's comment. A game that rewrites part of a name at run time
 * (DW__DATA_00 becomes DW__DATA_01) is matched only on the name as its code
 * holds it. A name two products write (the Japanese and US Virtua Fighter 2
 * both write VFIGHTER2_X) needs both rows, so it matches neither. */
const sigil_save_name_row sigil_save_name_table[] = {
    { "saturn", "T-17701G", "RAYMAN_NTS" },     /* Rayman (USA): sample rayman-bkr-bcr */
    { "saturn", "MK-81022", "PANDRA_ZWEI" },    /* Panzer Dragoon II Zwei (USA): sample pandra-zwei-bup; scan */
    { "saturn", "T-30401H", "THREE_DIRTY" },    /* Three Dirty Dwarves (USA): sample three-dirty-dwarves-bup */
    { "saturn", "MK-81803", "B_RANGERS__" },    /* Burning Rangers (USA): scan */
    { "saturn", "MK-81035", "GUARDIAN_HE" },    /* Guardian Heroes (USA): scan */
    { "saturn", "GS-9003", "GALE_RACER_" },     /* Gale Racer (Japan) (En,Ja) (1A): scan */
    { "saturn", "MK-081066", "LOBOQUAKE__" },   /* Quake (USA): scan */
    { "saturn", "MK-81012", "MANSION_01" },     /* Mansion of Hidden Souls, The (USA): scan */
    { "saturn", "MK-81015", "VIRTUACOP_1" },    /* Virtua Cop (USA) (8S, 12S): scan */
    { "saturn", "MK-81020", "NIGHTS_GOUR" },    /* NiGHTS into Dreams... (USA) (with 3D Control Pad) (RE): scan */
    { "saturn", "MK-81020", "NIGHTS___01" },    /* NiGHTS into Dreams... (USA) (with 3D Control Pad) (RE): scan */
    { "saturn", "MK-81029", "TOSHINDEN__" },    /* Battle Arena Toshinden Remix (USA): scan */
    { "saturn", "MK-81040", "BUG_TOO_SAV" },    /* Bug Too! (USA): scan */
    { "saturn", "MK-81043", "VIRTUACOP_2" },    /* Virtua Cop 2 (USA): scan */
    { "saturn", "MK-81049", "VF_KIDS_AJO" },    /* Virtua Fighter Kids (USA): scan */
    { "saturn", "MK-81067", "NIGHTS_GOUR" },    /* Christmas NiGHTS into Dreams... (USA): scan */
    { "saturn", "MK-81067", "NIGHTS_XMAS" },    /* Christmas NiGHTS into Dreams... (USA): scan */
    { "saturn", "MK-81085", "DAR2_CONFIG" },    /* Darius II (Europe): scan */
    { "saturn", "MK-81087", "MIGHTY_HITS" },    /* Mighty Hits (Europe): scan */
    { "saturn", "MK-81105", "VICTORYG" },       /* Worldwide Soccer - Sega International Victory Goal Edition (USA) (RE): scan */
    { "saturn", "MK-81123", "WWS98___" },       /* Worldwide Soccer '98 (USA) (En,Fr,Es): scan */
    { "saturn", "MK-81129", "WINTER_HEAT" },    /* Winter Heat (USA): scan */
    { "saturn", "MK-81202", "HANGONGP_02" },    /* Hang-On GP (USA): scan */
    { "saturn", "MK-81302", "OASIS2_SVD0" },    /* Legend of Oasis, The (USA): scan */
    { "saturn", "MK-81302", "OASIS2__SYS" },    /* Legend of Oasis, The (USA): scan */
    { "saturn", "T-10002H", "ROBO_PIT___" },    /* Robo Pit (USA): scan */
    { "saturn", "T-10002H", "TEST_PIT___" },    /* Robo Pit (USA): scan */
    { "saturn", "T-11506H50", "VIRTUALGOLF" },  /* Virtual Golf (Europe): scan */
    { "saturn", "T-12103H", "BRAINDEAD01" },    /* BrainDead 13 (USA): scan */
    { "saturn", "T-1219H", "MEGAMAN_X4_" },     /* Mega Man X4 (USA): scan */
    { "saturn", "T-1248G", "F_F_REVENGE" },     /* Final Fight Revenge (Japan): scan */
    { "saturn", "T-12511H", "FRANKENSTN" },     /* Frankenstein - Through the Eyes of the Monster (Europe): scan */
    { "saturn", "T-12518H", "ACTUAGOLFVL" },    /* VR Golf '97 (USA): scan */
    { "saturn", "T-12518H", "VRGOLFGAME" },     /* VR Golf '97 (USA): scan */
    { "saturn", "T-12518H", "VRGOLFPLAY" },     /* VR Golf '97 (USA): scan */
    { "saturn", "T-12519H", "FILL_HER_UP" },    /* Loaded (USA) (En,Fr): scan */
    { "saturn", "T-12519H", "FILL_HIM_UP" },    /* Loaded (USA) (En,Fr): scan */
    { "saturn", "T-12519H", "LOADED___00" },    /* Loaded (USA) (En,Fr): scan */
    { "saturn", "T-12520H", "P_P_THE_WEB" },    /* Pro-Pinball (USA): scan */
    { "saturn", "T-13001", "SHANG_TH_01" },     /* Shanghai - Triple-Threat (USA): scan */
    { "saturn", "T-1502H", "POPOITTO___" },     /* Hebereke's Popoitto (Europe): scan */
    { "saturn", "T-18007H", "DESTRUCTION" },    /* Mass Destruction (USA): scan */
    { "saturn", "T-21501G", "BRE_THRU_01" },    /* BreakThru! (Japan): scan */
    { "saturn", "T-30603G", "GVECTOR____" },    /* G Vector (Japan): scan */
    { "saturn", "T-31101H", "HIGHWAY2000" },    /* Highway 2000 (USA): scan */
    { "saturn", "T-3116G", "SAMSUPI_AMA" },     /* Samurai Spirits - Amakusa Kourin (Japan) (En,Ja,Es,Pt): scan */
    { "saturn", "T-3119G", "REALBOUT_SP" },     /* Real Bout Garou Densetsu Special (Japan) (Rev A): scan */
    { "saturn", "T-4802G", "RACE_DRIVIN" },     /* Race Drivin' (Japan) (2M): scan */
    { "saturn", "T-4804H", "PINBALLS__I" },     /* Last Gladiators - Digital Pinball (USA) (4S): scan */
    { "saturn", "T-5005H", "SHOCKWAVE__" },     /* Shockwave Assault (USA): scan */
    { "saturn", "T-5008H", "ROADRASH" },        /* Road Rash (USA): scan */
    { "saturn", "T-5009H", "NFS______00" },     /* Road & Track Presents - The Need for Speed (USA): scan */
    { "saturn", "T-5028H", "NASCAR_1998" },     /* NASCAR 98 (USA): scan */
    { "saturn", "T-6001G", "BOXING_____" },     /* King of Boxing, The (Japan): scan */
    { "saturn", "T-6005H", "BOXING_____" },     /* Center Ring Boxing (USA): scan */
    { "saturn", "T-6008H-50", "KEIO2______" },  /* Keio Flying Squadron 2 (Europe): scan */
    { "saturn", "T-7001H", "_SPOT_G_T_H" },     /* Spot Goes to Hollywood (USA): scan */
    { "saturn", "T-7502G", "ZAP_SNOW_00" },     /* Zap! Snowboarding Trix (Japan): scan */
    { "saturn", "T-7902H", "THUNDER2_02" },     /* Thunderstrike 2 (USA) (Rev A): scan */
    { "saturn", "T-7910H", "TOMBRAIDER_" },     /* Tomb Raider (USA): scan */
    { "saturn", "T-8101H", "SS_MYSTE_00" },     /* Myst (USA): scan */
    { "saturn", "T-8105H", "ACC_SFTM_01" },     /* Street Fighter - The Movie (USA): scan */
    { "saturn", "T-8109H", "QTRBCK96SAV" },     /* NFL Quarterback Club '96 (USA) (5S): scan */
    { "saturn", "T-8117H", "DRAGON_H_" },       /* DragonHeart - Fire & Steel (USA): scan */
    { "saturn", "T-8132H", "PB2X_STATUS" },     /* Bust-A-Move 2 - Arcade Edition (USA): scan */
    { "saturn", "T-8136H", "QTRBCK97SAV" },     /* NFL Quarterback Club 97 (USA): scan */
    { "saturn", "T-9501H-50", "PARODIUS___" },  /* Parodius (Europe): scan */
    { "saturn", "T-9509G", "GRADIUS_DP_" },     /* Gradius Deluxe Pack (Japan): scan */
    { "segacd", "G-6005", "DW__DATA_" },        /* Dark Wizard (Japan): scan; sample dark-wizard-brm (USA) */
    { "segacd", "G-6002", "SEGA_RISE_1" },      /* Rise of the Dragon - A Blade Hunter Mystery (Japan): scan */
    { "segacd", "G-6024", "LODOSS_SAVE" },      /* Record of Lodoss War (Japan): scan */
    { "segacd", "G-6032", "KAN_FLICKY_" },      /* Game no Kandume Vol. 1 (Japan): scan */
    { "segacd", "G-6032", "KAN_PYRAMID" },      /* Game no Kandume Vol. 1 (Japan): scan */
    { "segacd", "G-6034", "F1_HEAVENLY" },      /* Heavenly Symphony - Formula One World Championship 1993 (Japan): scan */
    { "segacd", "MK-4201", "JOE1_CD_001" },     /* Joe Montana's NFL Football (USA): scan */
    { "segacd", "MK-4442", "POWER_RANGR" },     /* Mighty Morphin Power Rangers (USA): scan */
    { "segacd", "MK-4657", "DUN_EXPL_00" },     /* Dungeon Explorer (USA): scan */
    { "segacd", "T-110035", "SEGAUSRISE1" },    /* Rise of the Dragon (USA) (RE): scan */
    { "segacd", "T-141014", "AISLE_LORD_" },    /* Kamen Rider ZO (Japan): scan */
    { "segacd", "T-32074", "AISLE_LORD_" },     /* Devastator (Japan): scan */
    { "segacd", "T-32104", "AISLE_LORD_" },     /* Annett Futatabi (Japan): scan */
    { "segacd", "T-50055", "FIFASOCCD94" },     /* FIFA International Soccer (USA): scan */
    { "segacd", "T-6300", "WILLYB__000" },      /* Adventures of Willy Beamish, The (USA): scan */
    { "segacd", "T-81025", "MORT_KOMBAT" },     /* Mortal Kombat Kanzenban (Japan): scan */
    { "dreamcast", "T13301N", "GUNDAM_US_" },   /* Gundam Side Story 0079 (USA): sample gundam-0079-flycast */
    { "dreamcast", "T1219N", "PJUSTICE_" },     /* Project Justice (USA): sample project-justice-dci */
};
const size_t sigil_save_name_table_count = sizeof(sigil_save_name_table) / sizeof(sigil_save_name_table[0]);

/* The id with spaces and a leading Sega CD type dropped: "GM G-6005  -00"
 * reads "G-6005-00". */
static void squeeze(const char *id, char *out, size_t cap) {
    if (strncmp(id, "GM ", 3) == 0 || strncmp(id, "AI ", 3) == 0) id += 3;
    size_t n = 0;
    for (; *id && n + 1 < cap; id++) {
        if (*id != ' ') out[n++] = *id;
    }
    out[n] = '\0';
}

/* The row's code, with nothing after it or a "-" version after it. */
static bool code_matches(const char *code, const char *id) {
    char squeezed[64];
    squeeze(id, squeezed, sizeof(squeezed));
    size_t n = strlen(code);
    return strncmp(squeezed, code, n) == 0 && (squeezed[n] == '\0' || squeezed[n] == '-');
}

static bool is_game(const sigil_save_name_row *row, const char *const *ids, size_t id_count) {
    for (size_t i = 0; i < id_count; i++) {
        if (ids[i] && code_matches(row->code, ids[i])) return true;
    }
    return false;
}

bool sigil_save_names_match(const sigil_save_name_row *rows, size_t count, const char *platform, const char *name,
                            const char *const *ids, size_t id_count) {
    bool mine = false, theirs = false;
    for (size_t i = 0; i < count; i++) {
        const sigil_save_name_row *row = &rows[i];
        if (strcmp(row->platform, platform) != 0 || strncmp(name, row->prefix, strlen(row->prefix)) != 0) continue;
        if (is_game(row, ids, id_count)) mine = true;
        else theirs = true;
    }
    return mine && !theirs;
}
