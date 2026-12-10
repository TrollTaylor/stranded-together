#include "body_table.hpp"

#include <cctype>
#include <cstring>

namespace st::bodies {
namespace {

// docs/game-data-index.md "Cutscene actor bodies" (decoded with tools/re/ds_archive.py).
// Ids are part of the wire format (STJ1 body_id): append only, never renumber.
// `offered`: set it only after a body passed a hidden tour run (spawned, validated, posed;
// docs/real-partner-body.md section 1). Ids 1-5: runs 184029 and 184259; all 16:
// tools/testenv/scenarios/real-body-tour-all.txt, runs 20261116-194441 and -200116.
// Ids 17-86 (2026-12-08, the user's decision: every body on the 77-joint human layout, every outfit variant; only true
// duplicates, the same art-part set, collapsed): docs/real-partner-body.md section 48. Offered after tools/testenv/scenarios/real-body-tour-new.txt run
// 20261209-092405 (every id showed, latched and drew Sam's pose in its frame); ids 17-51 also loaded in run
// 20261209-091150. Not offered: 20, 21, 38, 43, 45 (load and latch but draw nothing: wet/tar/particle/gold
// materials need the cutscene's own effect) and 68 (its frame missed the player; untested, not refused).
// `flags`: kSamSkeleton (body_rig/default_male, game data) and kRecommended (the launcher's top section).
constexpr Body kBodies[] = {
    {1, "sam", "Sam (porter suit)", "ds/entities/cinematics/demo_sam_clean", "514b5705-aaf0-a447-a82e-0bb83b855201", true, kSamSkeleton | kRecommended},
    {2, "porter", "Porter", "ds/entities/cinematics/demo_bdv_body_suits", "d210ec9c-8f91-bc43-816d-40173a5ad3cc", true, kSamSkeleton | kRecommended},
    {3, "fragile", "Fragile", "ds/entities/cinematics/demo_fgl_new", "336f4328-1381-4947-8e6d-7def29e654bd", true, 0},
    {4, "diehardman", "Die-Hardman", "ds/entities/cinematics/demo_dhm_body_new", "3e20c5a3-1829-1c46-a7af-12b8fa56a2d8", true, 0},
    {5, "cliff", "Cliff Unger", "ds/entities/cinematics/demo_fth_father_new02", "dcf18e42-aa86-6f45-85bd-db75052a185f", true, 0},
    {6, "porter_plain", "Bridges porter (no suit)", "ds/entities/cinematics/demo_bdv_body_def", "ab317812-6fce-ec44-874c-26532bfe3ba0", true, kSamSkeleton},
    {7, "deadman", "Deadman", "ds/entities/cinematics/demo_ddm_new", "4f44c8dd-c7ab-974c-9b55-fbeee6f33039", true, 0},
    {8, "heartman", "Heartman", "ds/entities/cinematics/demo_htm_body_def", "807b739b-397a-8741-bce1-6255fa332a0b", true, 0},
    {9, "mama", "Mama", "ds/entities/cinematics/demo_mam_body_def", "b164763f-300b-dd47-ba13-ececde97d6e4", true, 0},
    {10, "lockne", "Lockne", "ds/entities/cinematics/demo_lkn_body_def", "59612099-ba7c-f94a-9b8a-18032fac78e2", true, 0},
    {11, "amelie", "Amelie", "ds/entities/cinematics/demo_aml_body_new", "921db5fb-6fb7-f844-9a54-73075865ab29", true, 0},
    {12, "higgs", "Higgs", "ds/entities/cinematics/demo_hgs_body_def_new", "17cbc331-ea36-1043-a9f5-9871f6dcddde", true, 0},
    {13, "guard", "Bridges guard", "ds/entities/cinematics/demo_bgs_body_def_v01", "73817e25-9845-d443-b209-b3065497fb6e", true, kSamSkeleton},
    {14, "medic", "Bridges medic", "ds/entities/cinematics/demo_bme_body_def", "6b9fe7c0-630c-1442-a34f-717850672b80", true, kSamSkeleton},
    {15, "sam_mule", "Sam (MULE suit)", "ds/entities/cinematics/demo_sam_body_suitmule_demo_new", "ee0118b9-947a-fa46-b38d-bbacb6675c85", true, kSamSkeleton},
    {16, "fragile_suit", "Fragile (porter suit)", "ds/entities/cinematics/demo_fgl_body_suiti", "dbbb2d95-8583-f046-a5aa-fc7b0dafa8f6", true, kRecommended},
    {17, "sam_wear", "Sam (casual clothes)", "ds/entities/cinematics/demo_sam_body_wear_new", "e767883e-d25a-fe47-b9ea-36042ec28b37", true, kSamSkeleton},
    {18, "sam_private", "Sam (private room clothes)", "ds/entities/cinematics/demo_sam_body_private_02", "ca25139d-a1c2-7148-8f05-fafc0e1e859a", true, kSamSkeleton},
    {19, "sam_private_v01", "Sam (private room clothes, variant)", "ds/entities/cinematics/demo_apv_sam_body_private_v01", "cd9d5883-4546-9f4c-a2b1-17d06fdc7c8b", true, kSamSkeleton},
    {20, "sam_private_wet", "Sam (private room clothes, wet)", "ds/entities/cinematics/demo_sam_body_private_wet", "b9763b18-2dff-1849-b6c5-cad5a12188bf", false, kSamSkeleton},
    {21, "sam_private_tar", "Sam (private room clothes, tar)", "ds/entities/cinematics/demo_part_sam_body_private_tar_demo_new", "c31a6270-894f-a648-9800-5087faa2e0c8", false, kSamSkeleton},
    {22, "sam_naked", "Sam (naked)", "ds/entities/cinematics/demo_sam_body_naked_new", "b4193ac9-5111-124f-a5b4-cc0741f49bbb", true, kSamSkeleton},
    {23, "sam_mule_flutter", "Sam (MULE suit, flutter)", "ds/entities/cinematics/demo_sam_body_suitmule_flutter", "45a6025b-f22a-7746-86c2-c41f2ee636d8", true, kSamSkeleton},
    {24, "sam_child", "Sam (child)", "ds/entities/cinematics/demo_sam_body_child", "64b07ac0-bcc6-8142-b48b-255c66f4ef09", true, 0},
    {25, "fragile_aged", "Fragile (aged)", "ds/entities/cinematics/demo_fgl_body_aging", "1336c7c6-9691-5c43-8c79-7953db082454", true, 0},
    {26, "fragile_naked", "Fragile (naked)", "ds/entities/cinematics/demo_fgl_body_naked", "07b020e3-b308-6e4d-8331-44ac5fcddc12", true, 0},
    {27, "fragile_v01", "Fragile (black suit, variant)", "ds/entities/cinematics/demo_apv_fgl_body_def_v01", "7946706f-9551-8545-a437-a14b05d42a01", true, 0},
    {28, "diehardman_fbk", "Die-Hardman (flashback)", "ds/entities/cinematics/demo_dhm_body_fbk", "d1ac9a65-02d0-7f4d-921a-57113edeb392", true, kSamSkeleton},
    {29, "cliff_fbk", "Cliff (flashback)", "ds/entities/cinematics/demo_apv_fth_body_fbk_v00", "db5c4c49-dbfa-7840-b6bc-9b767501b44e", true, 0},
    {30, "cliff_vietnam", "Cliff (Vietnam war, tar)", "ds/entities/cinematics/demo_apv_fth_body_tar_pnt", "ad97c614-d3f8-7c40-b284-015dc7205212", true, 0},
    {31, "cliff_tar", "Cliff (tar)", "ds/entities/cinematics/demo_apv_fth_body_tar_v00", "5d5025f0-4a90-6046-b0ef-b0d6ec01efe9", true, 0},
    {32, "cliff_naked", "Cliff (naked)", "ds/entities/cinematics/demo_fth_body_naked", "80b4af28-271f-a944-96b0-23fa9a18134e", true, 0},
    {33, "deadman_lab", "Deadman (lab coat)", "ds/entities/cinematics/demo_ddm_body_lab", "eaf71f96-bd69-2e4d-bf11-39d24a976cb6", true, 0},
    {34, "deadman_wet", "Deadman (wet)", "ds/entities/cinematics/demo_ddm_body_def_wet", "0637eba1-c0aa-9b48-8408-7a2da3f95df4", true, 0},
    {35, "deadman_v01", "Deadman (variant 1)", "ds/entities/cinematics/demo_apv_ddm_body_def_v01", "356b9c95-0c94-4945-b2dd-987944485f45", true, 0},
    {36, "deadman_v02", "Deadman (variant 2)", "ds/entities/cinematics/demo_apv_ddm_body_def_v02", "04082299-d103-8f49-ae8b-54b4340c4591", true, 0},
    {37, "mama_v01", "Mama (variant)", "ds/entities/cinematics/demo_apv_mam_body_def_v01", "4267a6f3-6336-1448-b734-3a949f08a2ea", true, 0},
    {38, "mama_particle", "Mama (particles)", "ds/entities/cinematics/demo_mam_body_particle_def", "fc9b8d77-b747-7e4b-a92d-88866cc4d900", false, 0},
    {39, "lockne_ben", "Lockne (variant)", "ds/entities/cinematics/demo_lkn_body_ben", "1af0b37c-87ec-f74d-ba2e-334a4af20d42", true, 0},
    {40, "amelie_red", "Amelie (red dress)", "ds/entities/cinematics/demo_aml_body_red_new", "83080e2c-b88d-134c-b555-cac536d7cc40", true, 0},
    {41, "amelie_wet", "Amelie (red dress, wet)", "ds/entities/cinematics/demo_apv_aml_body_def_v01_wet", "3c0eca8d-5ceb-c44f-886c-067466373edc", true, 0},
    {42, "amelie_v02", "Amelie (variant 2)", "ds/entities/cinematics/demo_apv_aml_body_def_v02_new", "a292f213-8681-144c-a8b4-4fcbd40d0306", true, 0},
    {43, "amelie_gold", "Amelie (gold)", "ds/entities/cinematics/demo_aml_body_gold_demo", "0a93cdd7-58b6-b747-8a15-321f7168e9cc", false, 0},
    {44, "amelie_bridget", "Amelie (Bridget's body)", "ds/entities/cinematics/demo_aml_body_bgt", "a8ac1dc3-15bc-024d-8d51-cee89a457a8d", true, 0},
    {45, "higgs_gold", "Higgs (gold mask)", "ds/entities/cinematics/demo_hgs_body_gold_demo", "d46bf427-f688-ca40-90c3-71a9024e881c", false, 0},
    {46, "higgs_porter", "Higgs (porter disguise)", "ds/entities/cinematics/demo_hgs_body_bdv", "d7cf52f9-4cee-c441-a3f9-aefc1e4dbbda", true, 0},
    {47, "higgs_tar", "Higgs (tar)", "ds/entities/cinematics/demo_hgs_body_tar_demo", "ee71f2c6-1dbe-8148-9645-f9ba26424a24", true, 0},
    {48, "higgs_amelie", "Higgs (Amelie's beach)", "ds/entities/cinematics/demo_hgs_body_aml", "c4216958-717e-0548-9bde-bf9eb8ce1c09", true, 0},
    {49, "bridget", "Bridget", "ds/entities/cinematics/demo_bgt_body_def", "9b551760-ff36-cf4e-a6b3-5e16deab325d", true, 0},
    {50, "bridget_young", "Bridget (young, flashback)", "ds/entities/cinematics/demo_bgt_body_fbk", "c4428449-70d1-4d4d-99d7-dabb522ce394", true, 0},
    {51, "lisa", "Lisa", "ds/entities/cinematics/demo_lsa_body_def", "9dd75d09-656b-1245-8481-400c36f9913e", true, 0},
    {52, "porter_v01", "Porter (variant 1)", "ds/entities/cinematics/demo_bdv_body_suits_v01", "ed08d664-877a-7643-9c94-dc72ce494bc3", true, kSamSkeleton},
    {53, "porter_v02", "Porter (variant 2)", "ds/entities/cinematics/demo_bdv_body_suits_v02", "bbe1d0a2-4334-dc47-a8fa-e3de74acdc93", true, kSamSkeleton},
    {54, "bridges_captain", "Bridges captain", "ds/entities/cinematics/demo_bgm_body_captain_new", "201d09e9-599a-b74d-a7dc-23ea714d77a3", true, kSamSkeleton},
    {55, "bridges_captain_v01", "Bridges captain (variant)", "ds/entities/cinematics/demo_apv_bgm_body_captain_v01", "a46a13d9-d096-ac4b-aa73-fe5e6a28ca9e", true, kSamSkeleton},
    {56, "bridges_member", "Bridges member", "ds/entities/cinematics/demo_apv_bgm_body_def_v00", "4f8cc212-d445-4b43-bdfe-a47277ca4417", true, kSamSkeleton},
    {57, "bridges_member_v01", "Bridges member (variant)", "ds/entities/cinematics/demo_apv_bgm_body_def_v01", "a01c946b-9014-0743-8f4e-1acdd2315657", true, kSamSkeleton},
    {58, "bridges_driver", "Bridges driver", "ds/entities/cinematics/demo_bgm_body_driver_new", "a88fde94-4899-d04f-957e-2c6a40fb21b9", true, kSamSkeleton},
    {59, "bridges_driver_v01", "Bridges driver (variant)", "ds/entities/cinematics/demo_apv_bgm_body_driver_v01", "3f7ed3b1-33f6-db4d-bcb5-c051a6098550", true, kSamSkeleton},
    {60, "bridges_driver_ntm", "Bridges driver (variant 2)", "ds/entities/cinematics/demo_bgm_body_driver_ntm", "8a665367-85b7-5143-a285-68e97426e907", true, kSamSkeleton},
    {61, "guard_fbk", "Bridges guard (flashback)", "ds/entities/cinematics/demo_bgs_body_fbk", "9f972806-8763-2243-a82f-042ea95f0d3f", true, kSamSkeleton},
    {62, "medic_v01", "Bridges medic (variant)", "ds/entities/cinematics/demo_bme_body_def_v01", "8153e30f-8cba-b14e-b264-19733523693f", true, kSamSkeleton},
    {63, "doctor", "Bridges doctor", "ds/entities/cinematics/demo_bdm_body_def", "a2d2e2ee-b04b-1d4b-ad9e-179eca85e31c", true, kSamSkeleton},
    {64, "doctor_f", "Bridges doctor (woman)", "ds/entities/cinematics/demo_bdf_body_def", "37c5d844-c04c-4d4e-9fd1-090f3d1af42d", true, 0},
    {65, "security", "Security police", "ds/entities/cinematics/demo_part_spl_body_def_v00", "e0b318ad-1337-944e-bc31-705906d7b508", true, kSamSkeleton},
    {66, "security_v01", "Security police (variant 1)", "ds/entities/cinematics/demo_part_apv_spl_body_def_v01", "3e16b5b3-2994-384d-8fae-37368ee0766d", true, kSamSkeleton},
    {67, "security_v02", "Security police (variant 2)", "ds/entities/cinematics/demo_part_spl_body_def_v02", "03041d5b-62a1-9649-8c95-069fcb2c8678", true, kSamSkeleton},
    {68, "security_v02b", "Security police (variant 2b)", "ds/entities/cinematics/demo_part_apv_spl_body_def_v02", "d20859c5-0f5b-7c46-a9ee-0ceac3845b16", false, kSamSkeleton},
    {69, "security_v03", "Security police (variant 3)", "ds/entities/cinematics/demo_part_spl_body_def_v03", "6106f5e3-a94c-8248-9ca3-e5656e499396", true, kSamSkeleton},
    {70, "security_v04", "Security police (variant 4)", "ds/entities/cinematics/demo_part_spl_body_def_v04", "a70385e0-dc49-fa4d-a90a-f766f85bd2b2", true, kSamSkeleton},
    {71, "demens", "Demens (MULE terrorist)", "ds/entities/cinematics/demo_mut_body_def", "5f06a154-19a4-144d-a2c3-4926b4a5e6af", true, kSamSkeleton},
    {72, "demens_v01", "Demens (MULE terrorist, variant)", "ds/entities/cinematics/demo_apv_mut_body_def_v01", "a520ef4f-88d8-e34f-b2e4-63cdcd171f4a", true, kSamSkeleton},
    {73, "prepper", "Prepper", "ds/entities/cinematics/demo_ppm_body_def_v00", "6248135a-c16e-5448-abc7-e62ef9edb67b", true, kSamSkeleton},
    {74, "prepper_f", "Prepper (woman)", "ds/entities/cinematics/demo_ppf_body_jct_v00", "8df07e23-1ecb-5045-a505-94b1e0297aad", true, 0},
    {75, "prepper_f_v01", "Prepper (woman, variant)", "ds/entities/cinematics/demo_apv_ppf_body_def_v00", "248b1766-633b-c844-adaa-e11c694c925b", true, 0},
    {76, "soldier_ww1", "Soldier (World War I, tar)", "ds/entities/cinematics/demo_apv_wwo_body_def_tar_v01", "9fbe73e9-5882-614c-b286-431343ba3bdf", true, kSamSkeleton},
    {77, "soldier_ww1_v02", "Soldier (World War I, tar, variant 2)", "ds/entities/cinematics/demo_apv_wwo_body_def_tar_v02", "e5074a14-0311-1d48-923b-f4ac0870f70c", true, kSamSkeleton},
    {78, "soldier_ww1_v03", "Soldier (World War I, tar, variant 3)", "ds/entities/cinematics/demo_apv_wwo_body_def_tar_v03", "d57d9c5b-6e3e-0f49-a176-eefdcb356cb0", true, kSamSkeleton},
    {79, "soldier_ww1_v04", "Soldier (World War I, tar, variant 4)", "ds/entities/cinematics/demo_apv_wwo_body_def_tar_v04", "6e711233-e187-8741-80f2-0a31c371a801", true, kSamSkeleton},
    {80, "soldier_ww2", "Soldier (World War II)", "ds/entities/cinematics/demo_wwt_new", "e1a02528-f5a8-b54d-b6ce-d842770bcafe", true, kSamSkeleton},
    {81, "soldier_ww2_v01", "Soldier (World War II, variant 1)", "ds/entities/cinematics/demo_apv_wwt_body_def_v01", "a53be652-7e5a-4245-8852-b7d3d13fbad4", true, kSamSkeleton},
    {82, "soldier_ww2_v02", "Soldier (World War II, variant 2)", "ds/entities/cinematics/demo_apv_wwt_body_def_v02", "597bbde3-8fa0-2047-a2b3-56c5ae89db84", true, kSamSkeleton},
    {83, "soldier_ww2_v03", "Soldier (World War II, variant 3)", "ds/entities/cinematics/demo_apv_wwt_body_def_v03", "639d56df-bb38-d047-abb7-f2aa61556217", true, kSamSkeleton},
    {84, "soldier_ww2_v04", "Soldier (World War II, variant 4)", "ds/entities/cinematics/demo_apv_wwt_body_def_v04", "8e20e399-a9b8-934e-bbc9-af85209326da", true, kSamSkeleton},
    {85, "soldier_vietnam", "Soldier (Vietnam War)", "ds/entities/cinematics/demo_wvt_body_def", "884ce779-aaef-fc45-818c-7c925a1f56ac", true, kSamSkeleton},
    {86, "soldier_afghan", "Soldier (Afghanistan)", "ds/entities/cinematics/demo_wwa_body_def", "2a6e7fd9-dc11-ca41-9156-daa4f5a53e5d", true, kSamSkeleton},
};
constexpr std::size_t kCount = sizeof(kBodies) / sizeof(kBodies[0]);

int Hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

std::size_t Count() { return kCount; }
const Body& At(std::size_t i) { return kBodies[i < kCount ? i : 0]; }
const Body& Default() { return kBodies[0]; }

const Body* FindByKey(const char* key) {
    if (!key || !*key) return nullptr;
    for (const Body& b : kBodies) {
        const char* a = b.key;
        const char* k = key;
        while (*a && *k && std::tolower(static_cast<unsigned char>(*a)) == std::tolower(static_cast<unsigned char>(*k))) ++a, ++k;
        if (!*a && !*k) return &b;
    }
    return nullptr;
}

const Body* FindById(std::uint8_t id) {
    for (const Body& b : kBodies)
        if (b.id == id) return &b;
    return nullptr;
}

bool IsOffered(std::uint8_t id) {
    const Body* b = FindById(id);
    return b && b->offered;
}

std::size_t OfferedCount() {
    std::size_t n = 0;
    for (const Body& b : kBodies) n += b.offered ? 1 : 0;
    return n;
}

const Body& OfferedAt(std::size_t i) {
    for (const Body& b : kBodies)
        if (b.offered && i-- == 0) return b;
    return Default();
}

bool ParseGuid(const char* text, std::uint8_t (&out)[16]) {
    if (!text || std::strlen(text) != 36) return false;
    std::uint8_t raw[16] = {};
    unsigned n = 0;
    for (unsigned i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (text[i] != '-') return false;
            continue;
        }
        const int hi = Hex(text[i]), lo = Hex(text[i + 1]);
        if (hi < 0 || lo < 0) return false;
        raw[n++] = static_cast<std::uint8_t>(hi * 16 + lo);
        ++i;
    }
    if (n != 16) return false;
    // bytes_le: Data1 (4), Data2 (2), Data3 (2) little-endian, Data4 (8) as written.
    const std::uint8_t order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (unsigned i = 0; i < 16; ++i) out[i] = raw[order[i]];
    return true;
}

}  // namespace st::bodies
