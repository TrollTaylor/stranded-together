"""Story catalogue: the cutscene, demo-scene and movie lists the story jump tools pick by row (docs/dev-tools.md
"Story jump tools"), the demo rows' co-op columns and the runtime cut-root table (docs/coop-session.md "Cutscenes 1:1").

  python -I tools/re/gen_story_catalogue.py                 # tools/testenv/*.txt -> native/mod/story_catalogue.inc
  python -I tools/re/gen_story_catalogue.py --tsv <dir>     # first the three .txt from the research TSVs in <dir>
                                                            #   (cutscene_catalogue.tsv, demo_scene_catalogue.tsv,
                                                            #   movie_catalogue.tsv), then the .inc
  python -I tools/re/gen_story_catalogue.py --scan [--rescan] [--types P] [--game DIR]
                                                            # read the installed game's archives (tools/re/ds_archive.py):
                                                            #   demo-scenes.txt (legacy rows kept, new rows appended, the
                                                            #   co-op columns), cut-roots.txt, then the .inc
  python -I tools/re/gen_story_catalogue.py --check [--rescan] [--types P] [--game DIR]
                                                            # the scan's checks only (writes no list): the legacy rows
                                                            #   reproduced, no root GUID in two classes, rows sharing a
                                                            #   network, the H1/H3 walk-in candidates; exit 1 on a failure
                                                            #   (and stage 0's expected columns, rows and mirror list)

The checked-in lists hold names, GUIDs (Windows text; the raw bytes are its bytes_le, the order scene_rules GuidText
prints), Order No., episode and the scan's columns only. No game data, no paths: the build never needs the game's files.

--scan / --check need the installed game and decima-workshop's RTTI type dump for Death Stranding Director's Cut
(dsdc_types.json.gz, GPL, not shipped here; docs/game-data-index.md "How this was produced"). Put it at
tools/re/.cache/dsdc_types.json.gz (git-ignored) or pass --types. The scan's cache (tools/re/.cache/storyscan.json.gz, under
a minute to build) is reused until --rescan.

demo-review.txt is written by hand (the boss review): one line per demo row, keyed by its play fact GUID. A row with no
review line is 'unreviewed' and never followable.

What the scan can and cannot tell (the columns come from references, not from a decompile of the graph programs):
  * trig walkin: a script among the network's own Scene's child cores handles MsgTriggerEntered, references a CollisionTrigger
    of those cores and references the row's play or AlreadyPlaying fact (the cs00_s00200 shape). leadin: that script also
    references an *ingame_sequence* fact. area: nothing else references the play fact (the network starts itself once its
    Scene is active), or only a scene-activation handler does. node: anything else (a mission node, a message, a script).
  * play setter: who references the play fact besides its own network, the fact lists, pure readers (condition resources,
    Scenes, fact nodes) and the private room's / Game Over's system graphs. graph: only the mission's own graph; mixed: the
    graph and a script; script: a script; network: another demo network (that is also chain = 1), or nobody (it starts
    itself). A reference does not say read or write: graph is the only value that keeps scripts and networks out.
  * chain: another demo network (one with its own play-fact row) references the play fact (its program sets it at its end).
    Helper networks (effects, fades) without a row of their own are counted as readers.
  * issue #2 r5 stage 0 (class Stage0, docs/coop-session.md "Stage 0 catalogue columns"): room_parent, force_safe,
    allowed_parent and since columns, the Scene of rows the data gave none (own folder, else the parent's; unique only),
    the X2 rows, the X1 sub-roots in cut-roots.txt and the mirror allow-list mirror-facts.txt (its crc in the .inc).
    demo-review.txt also takes ok4 / boss4 (counted from cut_rows=4) and a root network GUID as the key of a row with no
    play fact.
"""
import gzip
import json
import os
import re
import struct
import sys
import uuid
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TESTENV = os.path.join(ROOT, "tools", "testenv")
INC = os.path.join(ROOT, "native", "mod", "story_catalogue.inc")
CACHE_DIR = os.path.join(ROOT, "tools", "re", ".cache")
SCAN_CACHE = os.path.join(CACHE_DIR, "storyscan.json.gz")
DEFAULT_TYPES = os.path.join(CACHE_DIR, "dsdc_types.json.gz")
DEFAULT_GAME = r"C:\Program Files (x86)\Steam\steamapps\common\DEATH STRANDING DIRECTORS CUT"
FILES = {"cut": "cutscenes.txt", "demo": "demo-scenes.txt", "movie": "movies.txt", "root": "cut-roots.txt",
         "review": "demo-review.txt", "mfact": "mirror-facts.txt"}
LEGACY_DEMO_ROWS = 51  # the hand-kept rows (round 32 archive walk + research TSVs); the scan appends after them

# the demo scenes' world -> area (the area table 0x143EA5A60)
WORLD_AREA = {
    "_l000_area00": 0, "_l100_area01": 100, "_l200_area02": 200, "_l300_area03": 300, "_l400_area04": 400,
    "_l500_warrior01": 500, "_l510_warrior02": 510, "_l520_warrior03": 520, "_l600_beach01": 600,
    "_l700_frange01": 700, "nm01": 1100, "nm02": 1200, "nm04": 1400,
}
# csNN -> episode (the research catalogue's "by csNN" rule)
CS_EPISODE = {"00": "0", "01": "1", "02": "2", "03": "3", "04": "4", "05": "7", "06": "8", "07": "9", "08": "11-12",
              "10": "14", "11": "14"}

# The demo rows' co-op columns (story_catalogue.hpp DemoRow): text in the .txt, the index in the .inc.
DEMO_CLASSES = ["story", "death", "special", "other"]           # special: knotspace / nightmare / ranking (per player)
TRIGS = ["none", "walkin", "area", "node"]                      # how the demo starts (chain is its own column)
SETTERS = ["unknown", "graph", "script", "network", "mixed"]    # who may set the play fact (mixed: the graph and a script)
REVIEWS = {"unreviewed": -1, "ok": 0, "boss": 1, "room": 2}  # room: plays in the private room (per player)
# The runtime roots' classes (story_catalogue.hpp RootClass). cutin: the generic terminal / delivery cut-ins.
ROOT_CLASSES = ["story", "mission", "death", "room", "cutin", "bb", "special", "other"]

DEMO_HEADER = ("# sequence\tScene GUID\torder\tepisode\tarea\troot SequenceNetwork GUID\tplay fact GUID (Global BooleanFact)\tplay fact name\t"
               "play fact persistent\tclass\tmission\ttrig\tleadin\tchain\tplay setter\tAlreadyPlaying fact GUID")


def rows(path):
    with open(path, encoding="ascii", newline="") as f:
        for line in f.read().splitlines():
            if not line.strip() or line.startswith("#"):
                continue
            yield line.split("\t")


def write_lines(path, lines):
    with open(path, "w", encoding="ascii", newline="\r\n") as f:
        f.write("\n".join(lines) + "\n")


def episode_of(name):
    if name.startswith("cs") and len(name) >= 4:
        return CS_EPISODE.get(name[2:4], "")
    return ""


def guid_ok(text):
    return str(uuid.UUID(text)) == text.lower()


def from_tsv(src):
    head = "# generated by tools/re/gen_story_catalogue.py --tsv; names, GUIDs (Windows text, raw = bytes_le), Order No., episode"
    cut = [head, "# name[/subcut]\tSequenceResource GUID\torders\tepisode"]
    for r in rows(os.path.join(src, "cutscene_catalogue.tsv")):
        r += [""] * (7 - len(r))
        name = r[0] + ("/" + r[1] if r[1] else "")
        assert guid_ok(r[3]), r
        cut.append("\t".join([name, r[3].lower(), r[5] or "-", r[6] or "-"]))
    demo = [head, DEMO_HEADER]
    # The root network, play fact and scan columns come from the archive walk (round 32, then --scan), not the research
    # TSVs: kept by name across --tsv.
    old = os.path.join(TESTENV, FILES["demo"])
    kept = {r[0]: r[5:] for r in rows(old) if len(r) > 8} if os.path.exists(old) else {}
    for r in rows(os.path.join(src, "demo_scene_catalogue.tsv")):
        r += [""] * (7 - len(r))
        assert not r[4] or guid_ok(r[4]), r  # two rows have no Scene GUID in the data: "-" (never matched)
        demo.append("\t".join([r[0], r[4].lower() or "-", r[3] or "0", episode_of(r[0]) or "-", str(WORLD_AREA.get(r[1], -1))] + kept.get(r[0], ["-", "-", "-", "0"])))
    movie = [head, "# MovieFile\tMovieResource GUID (ds/movies/movie_list)\torders\tepisode"]
    for r in rows(os.path.join(src, "movie_catalogue.tsv")):
        r += [""] * (7 - len(r))
        assert guid_ok(r[1]), r
        movie.append("\t".join([r[0], r[1].lower(), r[5] or "-", r[6] or "-"]))
    for k, lines in (("cut", cut), ("demo", demo), ("movie", movie)):
        write_lines(os.path.join(TESTENV, FILES[k]), lines)
        print(f"{FILES[k]}: {len(lines) - 2} rows")


# ---------------------------------------------------------------- the scan (game data -> cache)

# Cores read: every mission-folder core (scenes, scripts, networks), the mission graphs and fact lists, the generic demos, and
# every core whose name says sequence network (the resident terminal / private room / cinematics references / delivery demos).
SCAN_RX = re.compile(r"/gl_ld_mission/|^ds/mission/|^ds/generic_demo/|/sqn?_[^/]*$|/sqcs[^/]*$|_network[^/]*$|"
                     r"/area_common_ld/(terminal|privateroom)/|^ds/radio/", re.I)
# Cores whose external references (GUID + path) are kept: the mission data the trigger / setter rules read.
REFS_RX = re.compile(r"/gl_ld_mission/|^ds/mission/|^ds/generic_demo/", re.I)
# The Scene condition resources (issue #2 r5 stage 0: room_parent, force_safe and the mirror allow-list read them).
COND_TYPES = {"GraphConditionResource", "AndFactConditionResource", "OrFactConditionResource", "BoolFactConditionResource",
              "IntegerFactConditionResource", "EnumFactConditionResource"}
# Sequence events that make a network unsafe to force (a result screen, a fact pause): kept by type only.
PAUSE_EVENTS = {"DSDispResultGraphServiceFromSequenceEventResource", "KJPFactPauseSequenceEventResource"}
KEEP_TYPES = {"SequenceResource", "SequenceNetworkResource", "Scene", "CollisionTrigger", "EntityPlaceHolder", "BooleanFact",
              "IntegerFact", "EnumFact", "SequenceNetworkBooleanFactNode", "NodeConstantsResource", "BooleanFactValue",
              "GraphProgramResource"} | COND_TYPES | PAUSE_EVENTS
DECODE = {"SequenceResource": ("Name", "StopFrame"), "BooleanFact": ("Name", "Persistent"), "IntegerFact": ("Name", "Persistent"),
          "EnumFact": ("Name",), "SequenceNetworkBooleanFactNode": ("Fact", "FactContextType"), "CollisionTrigger": ("Orientation",),
          "Scene": ("Orientation", "ActivateCondition", "AutoStart", "NeedsLoadingScreen", "ActivationRadius", "StreamingCondition",
                    "ForceUnloadFact", "ForceDeactivateFact"),
          "GraphConditionResource": ("GraphProgramResource",), "AndFactConditionResource": ("Conditions", "IsInverted"),
          "OrFactConditionResource": ("Conditions", "IsInverted"),
          "BoolFactConditionResource": ("BooleanFact", "ContextMode", "IsInverted"),
          "IntegerFactConditionResource": ("IntegerFact", "ContextMode", "CompareType", "Value"),
          "EnumFactConditionResource": ("EnumFact", "ContextMode", "CompareType")}
# Same-core references (a kind 1 Ref holds only the GUID): which object types' bodies are searched for which other types'
# GUIDs. A Scene for its child Scenes (the parent chain), a graph program for its NodeConstantsResource, those for their facts.
INNER_REFS = {"Scene": {"Scene"}, "GraphProgramResource": {"NodeConstantsResource"},
              "NodeConstantsResource": {"BooleanFact", "IntegerFact", "EnumFact"}}
SCAN_VERSION = 2  # 2: the Scene conditions, force facts, same-core references and pause events (stage 0)
REF_PATH_RX = re.compile(rb"(ds|levels|entities|generated_content|localized)/[A-Za-z0-9_/\-\.]+")


def partial_decode(dec, cls, body, wanted):
    """The wanted fields of an object, reading its fields in serialized order only as far as the last one wanted."""
    out, pos, left = {}, 0, set(wanted)
    for m, _off, _fl in dec.fields(cls):
        v, pos = dec.read(m["type"], body, pos)
        if m["name"] in left:
            out[m["name"]] = v
            left.discard(m["name"])
            if not left:
                break
    return out


def scan_game(game_dir, types):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import ds_archive as da
    if not os.path.exists(types):
        raise SystemExit(f"no type dump at {types}: put dsdc_types.json.gz there (docs/game-data-index.md) or pass --types")
    os.makedirs(CACHE_DIR, exist_ok=True)
    g = da.Game(game_dir, CACHE_DIR)
    tn = da.TypeNames(types)
    dec = da.Decoder(tn)
    files, _ = da.parse_prefetch(g.read(da.PREFETCH_PATH))
    idx = g.index()
    paths = sorted({da.normalize_path(p) for p in files if SCAN_RX.search(p)})
    cores = {}
    bad = 0
    for i, p in enumerate(paths):
        if da.path_hash(p) not in idx:
            continue
        try:
            data = g.read(p)
        except (KeyError, ValueError):
            bad += 1
            continue
        want_refs = bool(REFS_RX.search(p))
        objs, bodies = [], []
        try:
            for _off, tid, _size, _g, body in da.read_core_objects(data):
                t = tn.name(tid)
                refs, ev = [], []
                if want_refs:
                    for m in REF_PATH_RX.finditer(body):
                        s = m.start()
                        if s >= 24 and struct.unpack_from("<I", body, s - 8)[0] == len(m.group(0)):
                            refs.append([str(uuid.UUID(bytes_le=body[s - 24:s - 8])), m.group(0).decode()])
                    if t == "GraphProgramResource":
                        ev = sorted({x.split("HandleEvent_", 1)[1] for x in da.embedded_strings(body) if "HandleEvent_" in x})
                if t not in KEEP_TYPES and not refs:
                    continue
                guid, _raw, _exact = da.object_guid(dec, tn, tid, body)
                o = {"t": t, "g": guid}
                if refs:
                    o["r"] = refs
                if ev:
                    o["ev"] = ev
                if t in DECODE:
                    try:
                        o["f"] = partial_decode(dec, t, body, DECODE[t])
                    except (ValueError, struct.error, IndexError, KeyError):
                        o["f"] = None
                objs.append(o)
                bodies.append(body)
        except ValueError:
            bad += 1
            continue
        if want_refs:
            for o, body in zip(objs, bodies):
                kinds = INNER_REFS.get(o["t"])
                if kinds:
                    inner = [x["g"] for x in objs if x["t"] in kinds and x["g"] != o["g"] and uuid.UUID(x["g"]).bytes_le in body]
                    if inner:
                        o["ir"] = inner
        if objs:
            cores[p] = objs
        if i % 5000 == 0:
            print(f"  scanned {i}/{len(paths)} paths", file=sys.stderr)
    with gzip.open(SCAN_CACHE, "wt", encoding="utf-8") as f:
        json.dump({"version": SCAN_VERSION, "cores": cores}, f)
    print(f"scan: {len(cores)} cores kept of {len(paths)} paths ({bad} unreadable) -> {SCAN_CACHE}")
    return cores


def load_scan(game_dir, types, rescan):
    if not rescan and os.path.exists(SCAN_CACHE):
        with gzip.open(SCAN_CACHE, "rt", encoding="utf-8") as f:
            c = json.load(f)
        if c.get("version") == SCAN_VERSION:
            return c["cores"]
    return scan_game(game_dir, types)


# ---------------------------------------------------------------- the analysis (cache -> rows)

EXC = re.compile(r"(?i)alreadyplay|already_play|direct_?play|1st_time|isjumpin|move_play|nightmare|ranking|is_loading|is_skipped|show_icon|_debug|_direct$")
SPECIAL = re.compile(r"(?i)knotspace|nightmare|ranking")
DEATH = re.compile(r"(?i)cs_?99|deathtrigger")
READ_TYPES = {"BoolFactConditionResource", "Scene", "SequenceNetworkBooleanFactNode"}  # reference types that only read a fact


def token(s):
    """csNN_sNNNNN of a name (sqCs02S00850, ldfn_00060_Cs02S00850_play, sqn_sqcs02s00850), None when it has none."""
    m = re.search(r"(?i)cs_?(\d\d)_?s?(\d{3,5})", s or "")
    return f"cs{m.group(1)}_s{int(m.group(2)):05d}" if m else None


def mission_of(path):
    m = re.search(r"/gl_ld_mission/(\d+)/", path)
    return int(m.group(1)) if m else 0


def area_of(path):
    m = re.match(r"levels/worlds/([^/]+)/", path)
    return WORLD_AREA.get(m.group(1), -1) if m else -1


def is_graph(path):
    """The mission's own graph (ds/mission/main_sub_mission/00010/00010_graph_resource, 00060/00060, 01010/01010_nxt)."""
    m = re.match(r"ds/mission/main_sub_mission/(\d+)/(\d+)(_graph_resource|_nxt)?\.core$", path)
    return bool(m and m.group(1) == m.group(2))


def is_system_reader(path):
    # The private room's and Game Over's system graphs read about 90 demo 'playing' flags (map-triggers A): counted as readers.
    return path.startswith("ds/mission/system/")


def is_factlist(path):
    return bool(re.search(r"/ld[fsp]n?_\d+|/lds_|/factdatabase", path))


def root_class_of_path(path):
    base = path.rsplit("/", 1)[-1].lower()
    if "/privateroom/" in path:
        return "room"
    if "/terminal/" in path or "ds/cinematics/cutscene/cs55/" in path or "sq_deliverydemo_" in base:
        return "cutin"
    if DEATH.search(base) or (path.startswith("ds/generic_demo/") and "cs99" in base):
        return "death"
    if SPECIAL.search(base):
        return "special"
    if path.startswith("ds/radio/") or "radio_sequence" in path:
        return "bb"
    if mission_of(path):
        return "mission"  # story when the scan pairs the root with a story row (below)
    return "other"


class Scan:
    def __init__(self, cores):
        self.cores = cores
        self.facts = {}     # guid -> (type, name, persistent, path)
        self.byref = {}     # guid -> set of (core path, referencing object type)
        for p, objs in cores.items():
            for o in objs:
                if o["t"] in ("BooleanFact", "IntegerFact") and o.get("f"):
                    self.facts[o["g"]] = (o["t"], o["f"].get("Name", ""), bool(o["f"].get("Persistent")), p)
                for rg, _rp in o.get("r", []):
                    self.byref.setdefault(rg, set()).add((p, o["t"]))
        self.netcores = {p: objs for p, objs in cores.items() if any(o["t"] == "SequenceNetworkResource" for o in objs)}

    def fact_name(self, g):
        f = self.facts.get(g)
        return f[1] if f else ""

    def handles(self, p, msg):
        return any(msg in o.get("ev", []) for o in self.cores.get(p, []))

    def refs_of(self, p):
        return {rg for o in self.cores.get(p, []) for rg, _rp in o.get("r", [])}


def analyse(cores):
    s = Scan(cores)
    # the networks: their SequenceResources (the runtime roots) and the Global mission facts their fact nodes read
    nets = {}
    for p, objs in s.netcores.items():
        seqs = [(o["g"], (o.get("f") or {}).get("Name", ""), (o.get("f") or {}).get("StopFrame") or 0) for o in objs if o["t"] == "SequenceResource"]
        gf = []
        for o in objs:
            f = o.get("f") or {}
            fa = f.get("Fact") or {}
            if o["t"] == "SequenceNetworkBooleanFactNode" and f.get("FactContextType") == "Global" and str(fa.get("path", "")).startswith("ds/mission/"):
                if fa["guid"] not in gf:
                    gf.append(fa["guid"])
        nets[p] = {"nets": [o["g"] for o in objs if o["t"] == "SequenceNetworkResource"], "seqs": seqs, "facts": gf}
    # the Scenes: their child cores (references), the network cores whose EntityPlaceHolder a child holds
    placeholder = {}
    for p, objs in cores.items():
        for o in objs:
            if o["t"] == "EntityPlaceHolder":
                for _rg, rp in o.get("r", []):
                    placeholder.setdefault(p, set()).add(rp + ".core")
    scenes_of_net = {}  # net core -> [(scene guid, scene core, children, fields)]
    for p, objs in cores.items():
        for o in objs:
            if o["t"] != "Scene":
                continue
            kids = sorted({rp + ".core" for _rg, rp in o.get("r", [])})
            for k in kids:
                for nc in placeholder.get(k, ()):
                    if nc in nets:
                        scenes_of_net.setdefault(nc, []).append((o["g"], p, kids, o.get("f") or {}))
    # the pairs: (network, own play fact) with the roots whose token is the fact's
    pairs = []
    for p, n in sorted(nets.items()):
        m = mission_of(p)
        if not m:
            continue
        cand = [q for q in n["seqs"] if not re.match(r"(?i)wait|terminate", q[1] or "")]
        named = [(g, s.fact_name(g)) for g in n["facts"]]
        plays = [(g, nm) for g, nm in named if re.search(r"(?i)play", nm) and not EXC.search(nm)]
        own = []
        for g, nm in plays:
            t = token(nm)
            roots = [q for q in cand if token(q[1]) == t]
            if roots:
                own.append((g, nm, roots))
        if not own and len(plays) == 1 and cand:
            # one play fact whose name does not carry its root's token (cs03_s00400, cs67_s00100): all its roots
            own.append((plays[0][0], plays[0][1], cand))
        for g, nm, roots in own:
            pairs.append({"core": p, "net": n["nets"][0], "play": g, "play_name": nm, "roots": roots, "mission": m})
    demo_nets = {q["core"] for q in pairs}
    out = []
    for q in pairs:
        p, g = q["core"], q["play"]
        t = token(q["play_name"]) or token(q["roots"][0][1])
        base = p.rsplit("/", 1)[-1]
        # cs99: deaths / repatriation; cs66: the nightmare rankings; no csNN at all: a helper network with a play fact of its own
        # (a rumble, the fake credits' terminals), not a demo.
        cls = ("death" if DEATH.search(base) or (t or "").startswith("cs99") else
               "special" if SPECIAL.search(base) or (t or "").startswith("cs66") else "story" if t else "other")
        # AlreadyPlaying: a fact with the row's token and 'already play'
        already = "-"
        for fg in nets[p]["facts"] + sorted(s.refs_of(p)):
            nm = s.fact_name(fg)
            if nm and re.search(r"(?i)already_?play", nm) and token(nm) == t:
                already = fg
                break
        # who references the play fact (other than its own network, the fact lists and pure readers)
        kinds = set()
        for rp, rt in s.byref.get(g, ()):
            if rp == p or is_factlist(rp) or is_system_reader(rp) or rt in READ_TYPES:
                continue
            if rp in s.netcores:
                if rp in demo_nets:
                    kinds.add("network")
            elif is_graph(rp):
                kinds.add("graph")
            else:
                kinds.add("script")
        chain = int("network" in kinds)
        # Only references are known (not reads against writes): graph = the mission graph is the only other referencer.
        setter = ("graph" if kinds == {"graph"} else "mixed" if kinds == {"graph", "script"} else "script" if "script" in kinds
                  else "network")
        # the network's own Scene, its triggers and scripts
        sc = scenes_of_net.get(p, [])
        scene = sc[0][0] if len(sc) == 1 else "-"
        if len(sc) > 1:  # several Scenes place it: the one in the network's own folder
            own_dir = p.rsplit("/", 1)[0]
            near = [x for x in sc if x[1].startswith(own_dir)]
            scene = near[0][0] if len(near) == 1 else "-"
        kids = sorted({k for x in sc for k in x[2]})
        triggers = {o["g"] for k in kids for o in cores.get(k, []) if o["t"] == "CollisionTrigger"}
        trig, leadin, walk_script = "none", 0, None
        for k in kids:
            if not s.handles(k, "MsgTriggerEntered"):
                continue
            r = s.refs_of(k)
            if r & triggers and (g in r or (already != "-" and already in r)):
                trig, walk_script = "walkin", k
                leadin = int(any("ingame_sequence" in s.fact_name(x).lower() for x in r))
                break
        if trig == "none":
            act = any((s.handles(rp, "MsgSceneDoneActivating") or s.handles(rp, "MsgSceneDoneSpawning")) for rp, _ in s.byref.get(g, ()))
            if not kinds or (act and setter != "graph"):
                trig = "area"   # starts itself (or on its scene's activation) once its Scene is active around Sam
            else:
                trig = "node"   # a mission node, a message or another script sets it
        f = s.facts.get(g)
        out.append({"name": t or base, "core": p, "net": q["net"], "play": g, "play_name": q["play_name"],
                    "persistent": int(bool(f and f[2])), "mission": q["mission"], "area": area_of(p), "cls": cls,
                    "trig": trig, "leadin": leadin, "chain": chain, "setter": setter, "already": already, "scene": scene,
                    "roots": q["roots"], "walk_script": walk_script, "triggers": sorted(triggers), "kinds": sorted(kinds),
                    "scene_fields": sc[0][3] if sc else {}})
    # the runtime roots: every SequenceResource of every network core
    root_row = {}
    for d in out:
        for rg, _n, _st in d["roots"]:
            root_row.setdefault(rg, d)
    roots = []
    for p, n in nets.items():
        cls = root_class_of_path(p)
        for rg, nm, stop in n["seqs"]:
            d = root_row.get(rg)
            c = "story" if cls == "mission" and d is not None and d["cls"] == "story" else cls
            roots.append({"guid": rg, "name": nm or "-", "stop": int(stop or 0), "cls": c, "mission": mission_of(p), "core": p, "pair": d})
    return s, out, roots


# ---------------------------------------------------------------- tables (rows -> .txt)

def legacy_rows():
    return [r for r in rows(os.path.join(TESTENV, FILES["demo"]))][:LEGACY_DEMO_ROWS]


def merge_demo(out):
    """The demo list: the legacy rows (first 9 columns kept) with the scan's columns, then every new pair. Stage 0's columns
    (room_parent, force_safe, allowed_parent, since) and rows (X2) are added by stage0()."""
    legacy = legacy_rows()
    by_pair = {(d["net"], d["play"]): d for d in out}
    lines, used = [], set()
    for r in legacy:
        since = r[19] if len(r) >= DEMO_COLS else ""  # stage 0 f: a Scene GUID added to a hand-kept row counts from cut_rows=4
        r = (r + ["-", "-", "-", "0"])[:9]
        d = by_pair.get((r[5], r[6]))
        if d:
            used.add((r[5], r[6]))
            extra = [d["cls"], str(d["mission"]), d["trig"], str(d["leadin"]), str(d["chain"]), d["setter"], d["already"]]
        else:  # no network (cs03_s01000, cs99_s00100): never followable
            cls = "death" if r[0].startswith("cs99") else "story"
            mis = re.search(r"_(\d{5})_", r[7] or "")
            extra = [cls, str(int(mis.group(1))) if mis else "0", "none", "0", "0", "unknown", "-"]
        lines.append(r + extra + (["0", "0", "-", since] if since else []))
    names = {r[0] for r in lines}
    new = sorted((d for d in out if (d["net"], d["play"]) not in used), key=lambda d: (d["mission"], d["name"], d["play_name"]))
    for d in new:
        nm = d["name"]
        if nm in names:  # a second row of one csNN (an _02 / _debug variant): its play fact's name after a '~'
            nm = f"{nm}~{d['play_name']}"
        names.add(nm)
        lines.append([nm, d["scene"], "0", episode_of(nm) or "-", str(d["area"]), d["net"], d["play"], d["play_name"], str(d["persistent"]),
                      d["cls"], str(d["mission"]), d["trig"], str(d["leadin"]), str(d["chain"]), d["setter"], d["already"]])
    return lines, new


def root_lines(roots, lines, s0=None):
    """cut-roots.txt. A root its own pair names keeps that pair's row. Stage 0 (s0 given): X1, a story-named root (a csNN token)
    of a network core that has rows, with no pair of its own (sqCs04S00150 in cs04_s00200's network), takes the core's first
    row; so does every story-named root of an X2 row's network. Its class becomes story when that row's is."""
    row_of = {}
    for i, r in enumerate(lines):
        row_of.setdefault((r[5], r[6]), i)
    core_row = {}
    if s0 is not None:
        for i, r in enumerate(lines):
            c = s0.netcore_of.get(r[5])
            if c and c not in core_row:
                core_row[c] = i
    rl = ["# generated by tools/re/gen_story_catalogue.py --scan: every SequenceResource of every sequence network core, the runtime",
          "# root a cut begin carries (scene_sync's root walk). Sorted by GUID bytes (storycat::FindRoot bisects).",
          "# root SequenceResource GUID\tName\tStopFrame\tclass\tmission\tdemo row (-1 none)"]
    seen = {}
    for r in roots:
        seen.setdefault(r["guid"], r)
    for r in sorted(seen.values(), key=lambda r: uuid.UUID(r["guid"]).bytes_le):
        d = r["pair"]
        row = row_of.get((d["net"], d["play"]), -1) if d else -1
        cls = r["cls"]
        if row < 0 and token(r["name"]) and r["core"] in core_row:
            row = core_row[r["core"]]
            if cls == "mission" and lines[row][9] == "story":
                cls = "story"
        rl.append("\t".join([r["guid"], re.sub(r"[^\x21-\x7e]", "_", r["name"]) or "-", str(r["stop"]), cls, str(r["mission"]), str(row)]))
    return rl, len(seen)


def write_scan_outputs(s, out, roots):
    lines, new = merge_demo(out)
    s0 = Stage0(s, lines)
    head = "# generated by tools/re/gen_story_catalogue.py (--tsv; --scan adds the co-op columns and the rows after the first 51)"
    write_lines(os.path.join(TESTENV, FILES["demo"]), [head, DEMO_HEADER] + ["\t".join(r) for r in lines])
    rl, n = root_lines(roots, lines, s0)
    write_lines(os.path.join(TESTENV, FILES["root"]), rl)
    write_lines(os.path.join(TESTENV, FILES["mfact"]), MFACT_HEAD + ["\t".join(m) for m in s0.mfact_lines()])
    print(f"demo-scenes.txt: {len(lines)} rows ({len(new)} new, {len(s0.x2)} X2); cut-roots.txt: {n} roots; "
          f"mirror-facts.txt: {len(s0.mfacts)} facts")


# ---------------------------------------------------------------- stage 0 (issue #2 r5): Scene conditions -> columns, mirror list

# scn_private_room_instances (ds/mission/system/scenes), gated by ldf_scene_active_privateroom: a demo Scene under it plays in
# the private room's streamed world, which is per player (round 48): never mirrored for, forced, pulled or teleported to.
PRIVATE_ROOM_SCENE = "822c90bd-3048-b843-9196-d5807b6c5ca8"
BOSS_MISSIONS = {615, 20615, 20610}  # scenerules::BossFightCutMission (Higgs, puppet mode)
# Fact name classes (the r5 plan, section 2 stage 0 d). T: per player (where this player's Sam is, which terminal or room he
# is in): never mirrored. X: debug. D: difficulty / nightmare / ranking. Then per class (the order of the tests matters):
# G any IntegerFact; F an earlier demo's flag or a Scene force fact; C a scene condition; P the rest (order / mission state).
T_FACT = re.compile(r"(?i)privateroom|_terminal_\d|is_in_|is_near|check_mission_scene_active")
X_FACT = re.compile(r"(?i)debug")
D_FACT = re.compile(r"(?i)nightmare|ranking|difficulty")
F_FACT = re.compile(r"(?i)already_?play|_end$|_end_|finished|demo_play|play_count|unload|unlocad|deactivate")
C_FACT = re.compile(r"(?i)activat|_active|streaming|stream_|_condition|start_demo|can_order|can_play|marker|lighting")
MFACT_CLASSES = ["C", "P", "F", "G"]  # story_catalogue.hpp MFactClass
MFACT_HEAD = ["# generated by tools/re/gen_story_catalogue.py --scan: the fact mirror's allow-list (issue #2 r5 stage 0 d): every",
              "# Global-context bool / int fact a story row's own or ancestor Scene condition reads, and the row Scenes' force facts,",
              "# minus play facts, sequence network fact-node facts, per-player (T), debug and difficulty facts, and facts a boss",
              "# row's Scene reads. class C scene condition (both ways), P order / mission state, F earlier-demo flag, G int (P/F/G",
              "# rising only). owners: rows whose AlreadyPlaying / force / finished fact it is; readers: rows whose Scene chain reads it.",
              "# fact GUID\tname\tkind\tclass\trising\tpersistent\towner rows\treader rows"]
# Rows whose Scene an ancestor may be overridden with (stage 0 c): only a demo's own '_parent' Scene (sq_cs03_s00100_parent).
ALLOWED_PARENT_CORE = re.compile(r"/sq_(cs\d\d_s\d{5})_parent\.core$")
# X2 (stage 0 g): story networks with no play fact and no row, which start themselves once their Scene is active (CUTPLAN's
# idle start covers them). The three flashback '_after' networks stay out until a parent probe shows they are not under the
# private room.
X2_NETS = ("sqn_00610_demo_cs07_s00500.core", "sqn_sqcs76s02450.core")
# What the r5 plan's research says the columns must hold (--check fails when the scan disagrees).
EXPECT_ROOM_PARENT = {"cs01_s00100", "cs02_s00320", "cs02_s00500", "cs02_s01200", "cs02_s01250", "cs03_s00200", "cs03_s00400",
                      "cs03_s00500", "cs05_s01470", "cs07_s00700", "cs08_s00100", "cs11_s00100"}  # rows not reviewed room
# rows by index (crit_rows.txt): boss 36-38 / 60 / 61 / 117, pause 49 / 64 / 67 / 159-161 and the X2 cs76_s02450, multi-network
# Scenes 30 / 78 (cs04_s00300 ACT pair), 70 (cs03_s01150), 91 / 92 (cs05_s00100 / 00150), 176 / 179 (cs10_s00200 / 00350), the
# beach walk 164 (C12: its parent reads ldfp_00650_is_in_sam_beach), room parents 6 / 17
EXPECT_NOT_FORCE_SAFE = {36, 37, 38, 60, 61, 117, 49, 64, 67, 159, 160, 161, 30, 78, 70, 91, 92, 176, 179, 164, 6, 17}
EXPECT_ALLOWED_PARENT = {"cs03_s00100", "cs03_s00100_parent"}
EXPECT_L_SCENES = {"cs02_s03610", "cs03_s00150", "cs76_s00420", "cs08_s01000", "cs06_s00900"}  # cs53_s12010: no Scene places it
EXPECT_X1_ROOTS = {"sqCs04S00150", "sqCs05S00915", "sqCs05S00916", "sqCs05S00917_02", "sqCs07S00090", "sqCs07S00710",
                   "sqCs09S00440_SequenceNode_Sequence_02", "sqCs10S00395_02", "sqCs10S00395_03", "sqCs10S00510_SequenceNode_Sequence",
                   "sqCs10S90000_SequenceNode_Sequence", "sqCs56S50125", "sqCs56S50145", "sq_cs03_s00490_SequenceNode_Sequence",
                   "sqCs00S00110"}
DEMO_COLS = 20  # demo-scenes.txt: 16 scan columns, then room_parent, force_safe, allowed_parent GUID, since


class Stage0:
    """The Scene side of the catalogue (scan cache v2): each row's Scene, its ancestors and their conditions' facts; the columns
    room_parent / force_safe / allowed_parent / since; the X2 rows; the mirror allow-list. Mutates `lines` (columns, rows)."""

    def __init__(self, s, lines):
        self.s = s
        cores = s.cores
        self.idx = {}
        for p, objs in cores.items():
            for o in objs:
                self.idx.setdefault(o["g"], []).append((p, o))
        # a Scene's parents: a Scene of the same core whose body holds its GUID, or one that references it with a path
        self.parents = {}
        for p, objs in cores.items():
            for o in objs:
                if o["t"] == "Scene":
                    for x in o.get("ir", []):
                        self.parents.setdefault(x, set()).add(o["g"])
                    for rg, _rp in o.get("r", []):
                        self.parents.setdefault(rg, set()).add(o["g"])
        # network cores: by root SequenceNetwork GUID; the Scenes that place each (EntityPlaceHolder in a child core)
        self.netcore_of = {}
        for p, objs in s.netcores.items():
            for o in objs:
                if o["t"] == "SequenceNetworkResource":
                    self.netcore_of.setdefault(o["g"], p)
        placeholder = {}
        for p, objs in cores.items():
            for o in objs:
                if o["t"] == "EntityPlaceHolder":
                    for _rg, rp in o.get("r", []):
                        placeholder.setdefault(p, set()).add(rp + ".core")
        self.nets_of_scene, self.scenes_of_net = {}, {}
        for p, objs in cores.items():
            for o in objs:
                if o["t"] != "Scene":
                    continue
                for _rg, rp in o.get("r", []):
                    for nc in placeholder.get(rp + ".core", ()):
                        if nc in s.netcores:
                            self.nets_of_scene.setdefault(o["g"], set()).add(nc)
                            self.scenes_of_net.setdefault(nc, set()).add(o["g"])
        self.pause = {p for p, objs in s.netcores.items() if any(o["t"] in PAUSE_EVENTS for o in objs)}
        self.notes = []
        self.lines = lines
        self.x2 = self.add_x2()
        self.fix_scenes()
        self.columns()
        self.mirror()

    # ---- the data
    def obj(self, ref, here):
        if not ref:
            return None, None
        want = ref["path"] + ".core" if ref.get("path") else here
        c = self.idx.get(ref["guid"], [])
        for p, o in c:
            if p == want:
                return p, o
        return c[0] if c else (None, None)

    def scene(self, guid):
        for p, o in self.idx.get(guid, []):
            if o["t"] == "Scene":
                return p, o
        return None, None

    def cond_facts(self, ref, here, depth=0):
        """[(fact GUID, context)] a condition reads (And/Or nested <= 4, a graph program's NodeConstantsResource facts); a
        GUID None for a part that does not resolve."""
        p, o = self.obj(ref, here)
        if not o or depth > 4:
            return [(None, "?")]
        t, f = o["t"], o.get("f") or {}
        if t == "GraphConditionResource":
            pp, prog = self.obj(f.get("GraphProgramResource"), p)
            if not prog:
                return [(None, "graph")]
            out = []
            ncs = [self.obj({"guid": x}, pp) for x in prog.get("ir", [])] + [self.obj({"guid": rg, "path": rp}, pp) for rg, rp in prog.get("r", [])]
            for _np, nc in ncs:
                if nc and nc["t"] == "NodeConstantsResource":
                    out += [(x, "graph") for x in nc.get("ir", [])] + [(rg, "graph") for rg, _rp in nc.get("r", []) if rg in self.s.facts]
            return out
        if t in ("AndFactConditionResource", "OrFactConditionResource"):
            return [x for r in (f.get("Conditions") or []) for x in self.cond_facts(r, p, depth + 1)]
        for k in ("BooleanFact", "IntegerFact", "EnumFact"):
            if k in f:
                return [((f.get(k) or {}).get("guid"), str(f.get("ContextMode")))]
        return [(None, t)]

    def scene_facts(self, guid):
        """The facts a Scene's ActivateCondition and StreamingCondition read."""
        p, o = self.scene(guid)
        f = (o or {}).get("f") or {}
        out = []
        for k in ("ActivateCondition", "StreamingCondition"):
            if f.get(k):
                out += self.cond_facts(f[k], p)
        return out

    def force_facts(self, guid):
        p, o = self.scene(guid)
        f = (o or {}).get("f") or {}
        return [f[k]["guid"] for k in ("ForceUnloadFact", "ForceDeactivateFact") if f.get(k)]

    def ancestors(self, guid):
        """[(Scene GUID, its core)] of every Scene above `guid` (all parents, breadth first, 4 levels)."""
        out, seen, level = [], {guid}, [guid]
        for _ in range(4):
            nxt = []
            for x in level:
                for pg in sorted(self.parents.get(x, ())):
                    if pg not in seen:
                        seen.add(pg)
                        nxt.append(pg)
                        out.append((pg, self.scene(pg)[0] or ""))
            level = nxt
        return out

    def fact_kind(self, g):
        f = self.s.facts.get(g)
        return {"BooleanFact": "bool", "IntegerFact": "int"}.get(f[0]) if f else None

    # ---- stage 0 g: X2 rows (appended; since 4)
    def add_x2(self):
        added = []
        names = {r[0] for r in self.lines}
        for nc in sorted(self.s.netcores):
            if not nc.endswith(tuple("/" + x for x in X2_NETS)):
                continue
            net = next(o["g"] for o in self.s.netcores[nc] if o["t"] == "SequenceNetworkResource")
            if any(r[5] == net for r in self.lines):
                continue
            nm = token(nc.rsplit("/", 1)[-1]) or nc.rsplit("/", 1)[-1]
            assert nm not in names, nm
            sc = sorted(self.scenes_of_net.get(nc, ()))
            already = "-"
            for g in sorted(self.s.refs_of(nc)):
                if re.search(r"(?i)already_?play", self.s.fact_name(g)) and token(self.s.fact_name(g)) == nm:
                    already = g
            self.lines.append([nm, sc[0] if len(sc) == 1 else "-", "0", episode_of(nm) or "-", str(area_of(nc)), net, "-", "-", "0",
                               "story", str(mission_of(nc)), "area", "0", "0", "network", already, "0", "0", "-", "4"])
            added.append(len(self.lines) - 1)
        return added

    # ---- stage 0 f: the Scene of a story row the scan could not place (none or several): the Scene in the network's own
    # folder, else in its parent folder (or one level below it); of several, the one whose condition reads the row's play fact
    def fallback_scene(self, nc, play):
        sc = sorted(self.scenes_of_net.get(nc, ()))
        if len(sc) > 1:
            own = [g for g in sc if play != "-" and any(x == play for x, _c in self.scene_facts(g))]
            return own[0] if len(own) == 1 else None
        if sc:
            return sc[0]
        d = nc.rsplit("/", 1)[0]
        for folder, deep in ((d, 1), (d.rsplit("/", 1)[0], 2)):
            got = []
            for p, objs in self.s.cores.items():
                if p.startswith(folder + "/") and p[len(folder) + 1:].count("/") < deep:
                    got += [o["g"] for o in objs if o["t"] == "Scene"]
            if len(got) == 1:
                return got[0]
            if got:
                return None
        return None

    def fix_scenes(self):
        for i, r in enumerate(self.lines):
            r += [""] * (DEMO_COLS - len(r))
            if not r[19]:
                r[16:20] = ["0", "0", "-", "0"]
            if r[1] != "-" or r[5] == "-" or r[9] != "story":
                continue
            nc = self.netcore_of.get(r[5])
            g = self.fallback_scene(nc, r[6]) if nc else None
            if g:
                r[1], r[19] = g, "4"
                self.notes.append(f"row {i} {r[0]}: Scene {g} ({(self.scene(g)[0] or '').rsplit('/', 1)[-1]}), bound from cut_rows=4")
            else:
                self.notes.append(f"row {i} {r[0]}: no Scene places its network (stays zero)")

    # ---- stage 0 a-c: room_parent, allowed_parent, force_safe
    def columns(self):
        rev = reviews(with_since=True)
        self.review = {}
        for i, r in enumerate(self.lines):
            key = r[6] if r[6] != "-" else r[5]
            self.review[i] = rev.get(key, (-1, 0))[0]
        self.chain, self.why = {}, {}
        for i, r in enumerate(self.lines):
            self.chain[i] = self.ancestors(r[1]) if r[1] != "-" else []
        for i, r in enumerate(self.lines):
            anc = self.chain[i]
            room = any(g == PRIVATE_ROOM_SCENE for g, _p in anc)
            tok = token(r[0])
            allowed = [g for g, p in anc if (m := ALLOWED_PARENT_CORE.search(p)) and m.group(1) == tok]
            r[16] = str(int(room))
            r[18] = allowed[0] if allowed else "-"
            self.why[i] = self.force_safe_why(i, room, allowed[0] if allowed else None)
            r[17] = str(int(self.why[i] is None))

    def force_safe_why(self, i, room, allowed):
        """Why row i's Scene may not be forced active on the guest (route R2), None when it may."""
        r = self.lines[i]
        if r[9] != "story" or int(r[10]) <= 0:
            return "not a mission's story row"
        if r[1] == "-":
            return "no Scene GUID"
        if self.review[i] in (REVIEWS["boss"], REVIEWS["room"]) or int(r[10]) in BOSS_MISSIONS:
            return "boss or private room review"
        if room:
            return "under the private room's Scene"
        nc = self.netcore_of.get(r[5])
        if nc in self.pause:
            return "its network shows a result screen or pauses on a fact"
        # another catalogued network of its Scene that the forced activation would start (self / ACT), or whose walk-in volume
        # it would make live where she stands (cs10_s00350 beside cs10_s00200); a variant of the same cut (the WW 'blink'
        # networks: the same csNN token) is not another cut
        for other in sorted(self.nets_of_scene.get(r[1], ())):
            if other == nc:
                continue
            for j, q in enumerate(self.lines):
                if self.netcore_of.get(q[5]) == other and q[11] in ("area", "walkin") and                         not (q[11] == "walkin" and token(q[0]) and token(q[0]) == token(r[0])):
                    return f"another self-started or walk-in network in its Scene (row {j} {q[0]})"
        for g, _p in self.chain[i]:
            if g == allowed:
                continue
            if any(x and T_FACT.search(self.s.fact_name(x)) for x, _c in self.scene_facts(g)):
                return "an ancestor's condition reads a per-player fact"
        return None

    # ---- stage 0 d: the mirror allow-list
    def mirror(self):
        lines = self.lines
        plays = {r[6] for r in lines if r[6] != "-"}
        node_facts = set()
        for objs in self.s.netcores.values():
            for o in objs:
                fa = (o.get("f") or {}).get("Fact") or {}
                if o["t"] == "SequenceNetworkBooleanFactNode" and fa.get("guid"):
                    node_facts.add(fa["guid"])
        # issue #2 r5 stage 4: a catalogued row's own AlreadyPlaying fact stays on the list even when a network fact node
        # writes it (the F rule: its owner row's cut ended on the host, nothing of it runs here). It is what keeps her copy of
        # a demo she missed from playing later (stage 4 run 2: ldf_00010_Cs00S00200_AlreadyPlaying gates cs00_s00200's Scene)
        already = {r[15] for r in lines if r[15] != "-"}
        readers, owners, ctx, boss_read = {}, {}, {}, set()
        for i, r in enumerate(lines):
            if r[1] == "-":
                continue
            boss = self.review[i] == REVIEWS["boss"] or int(r[10]) in BOSS_MISSIONS
            for g in [r[1]] + [a for a, _p in self.chain[i]]:
                for x, c in self.scene_facts(g):
                    if not x:
                        continue
                    if boss:
                        boss_read.add(x)
                    readers.setdefault(x, set()).add(i)
                    ctx.setdefault(x, set()).add(c)
            for x in self.force_facts(r[1]) + ([r[15]] if r[15] != "-" else []):
                owners.setdefault(x, set()).add(i)
                if boss:
                    boss_read.add(x)
        tok_rows = {}
        for i, r in enumerate(lines):
            if token(r[0]):
                tok_rows.setdefault(token(r[0]), set()).add(i)
        self.mfacts, self.excluded = [], Counter()

        def story(i):
            r = lines[i]
            return r[9] == "story" and int(r[10]) > 0 and self.review[i] != REVIEWS["boss"] and int(r[10]) not in BOSS_MISSIONS

        for g in sorted(set(readers) | set(owners), key=lambda x: self.s.fact_name(x) or x):
            name, kind = self.s.fact_name(g), self.fact_kind(g)
            rd, ow = readers.get(g, set()), set(owners.get(g, set()))
            why = (None if any(story(i) for i in rd | ow) else "no story row") or \
                  ("not a bool or int fact" if not kind else None) or \
                  ("a play fact" if g in plays else None) or ("a network fact node's" if g in node_facts and g not in already else None) or \
                  ("per player (T)" if T_FACT.search(name) else None) or ("debug" if X_FACT.search(name) else None) or \
                  ("difficulty" if D_FACT.search(name) else None) or ("a boss row's Scene reads it" if g in boss_read else None) or \
                  ("not the Global context" if ctx.get(g, {"graph"}) - {"graph", "Global"} else None)
            if why:
                self.excluded[why] += 1
                continue
            cls = "G" if kind == "int" else "F" if F_FACT.search(name) or (g in owners and g not in readers) else \
                  "C" if C_FACT.search(name) else "P"
            if cls in ("F", "G"):
                ow |= tok_rows.get(token(name), set()) if token(name) else set()
            pers = int(bool(self.s.facts[g][2]))
            self.mfacts.append({"guid": g, "name": name, "kind": kind, "cls": cls, "rising": int(cls != "C"), "pers": pers,
                                "owners": sorted(ow), "readers": sorted(rd)})

    def mfact_lines(self):
        j = lambda v: ",".join(str(x) for x in v) or "-"
        return [[m["guid"], m["name"], m["kind"], m["cls"], str(m["rising"]), str(m["pers"]), j(m["owners"]), j(m["readers"])]
                for m in self.mfacts]


# ---------------------------------------------------------------- the checks

# story-pack slots (testenv-saves/story-pack/STORY-PACK.txt) -> the mission they hold in progress
STORY_PACK_MISSIONS = {10: "story 10 / 15 (Order 1 in progress)", 20: "story 11 (Order 2 in progress)",
                       30: "story 12 (Order 3 completed)", 60: "story 13 (Order 5 in progress)"}


def check_stage0(s, out, roots):
    """Stage 0's columns, rows and list against the r5 plan's research (section 2 stage 0 a-i)."""
    ok = True
    lines, _new = merge_demo(out)
    before = [r[1] for r in lines]
    s0 = Stage0(s, lines)
    print("== stage 0: per row (room_parent, force_safe or why not, allowed parent, since)")
    for i, r in enumerate(lines):
        if r[9] != "story":
            continue
        print(f"  row {i:3d} {r[0][:40]:<40} room {r[16]} safe {r[17]} {'' if r[17] == '1' else '(' + str(s0.why[i]) + ')'}"
              f"{' allowed ' + r[18][:8] if r[18] != '-' else ''}{' since ' + r[19] if r[19] != '0' else ''}")
    for n in s0.notes:
        print("  " + n)
    rp = {lines[i][0] for i in range(len(lines)) if lines[i][16] == "1" and s0.review[i] != REVIEWS["room"]}
    print(f"== room_parent rows not reviewed room: {len(rp)} (expected {len(EXPECT_ROOM_PARENT)})")
    if rp != EXPECT_ROOM_PARENT:
        print(f"  MISMATCH: extra {sorted(rp - EXPECT_ROOM_PARENT)}, missing {sorted(EXPECT_ROOM_PARENT - rp)}")
        ok = False
    bad = [i for i in EXPECT_NOT_FORCE_SAFE if lines[i][17] != "0"] + [i for i, r in enumerate(lines) if r[16] == "1" and r[17] == "1"]
    bad += [i for i in s0.x2 if lines[i][0] == "cs76_s02450" and lines[i][17] != "0"]
    print(f"== force_safe: {sum(r[17] == '1' for r in lines)} rows; known-unsafe rows forced safe: {sorted(bad) or 'none'}")
    ok = ok and not bad
    ap = {r[0] for r in lines if r[18] != "-"}
    print(f"== allowed_parent rows: {sorted(ap)}")
    ok = ok and ap == EXPECT_ALLOWED_PARENT
    ls = {r[0] for i, r in enumerate(lines) if r[19] == "4" and i not in s0.x2}
    print(f"== Scene GUIDs found by stage 0 f (since 4): {sorted(ls)}")
    ok = ok and ls == EXPECT_L_SCENES
    changed = [i for i, g in enumerate(before) if g != "-" and lines[i][1] != g]
    print(f"== rows whose Scene GUID changed: {changed or 'none'}")
    ok = ok and not changed
    print(f"== X2 rows: {[(i, lines[i][0], lines[i][1][:8]) for i in s0.x2]}")
    ok = ok and len(s0.x2) == len(X2_NETS) and all(lines[i][1] != "-" for i in s0.x2)
    rl, _n = root_lines(roots, lines, s0)
    base, _n = root_lines(roots, lines)
    x1 = [(a.split("	"), b.split("	")) for a, b in zip(rl, base) if a != b]
    print(f"== roots paired by stage 0 (X1 / X2): {len(x1)}")
    for a, b in x1:
        print(f"  {a[1]}: row {b[5]} -> {a[5]} {lines[int(a[5])][0]} ({b[3]} -> {a[3]})")
    got = {a[1] for a, _b in x1}
    miss = EXPECT_X1_ROOTS - got
    print(f"  expected X1 roots not paired: {sorted(miss) or 'none'}")
    ok = ok and not miss and all(int(b[5]) == -1 for _a, b in x1)
    plays = {r[6] for r in lines if r[6] != "-"}
    mf = s0.mfacts
    print(f"== mirror allow-list: {len(mf)} facts {dict(Counter(m['cls'] for m in mf))}; excluded {dict(s0.excluded)}; "
          f"crc 0x{crc32_mfacts([(m['guid'], int(m['kind'] == 'int')) for m in mf]):08x}")
    for m in mf:
        print(f"  {m['cls']} {m['kind']:<4} {m['name']:<52} owners {m['owners']} readers {m['readers'][:12]}")
    leak = [m["name"] for m in mf if m["guid"] in plays or T_FACT.search(m["name"]) or X_FACT.search(m["name"]) or D_FACT.search(m["name"])]
    print(f"  play / T / X / difficulty facts in the list: {leak or 'none'}")
    ok = ok and not leak and 60 <= len(mf) <= 184
    print("STAGE 0 CHECK " + ("PASSED" if ok else "FAILED"))
    return ok


def check(s, out, roots):
    ok = True
    legacy = legacy_rows()
    by_pair = {(d["net"], d["play"]): d for d in out}
    print("== legacy rows reproduced by the scan (net, play fact, name, persistent, area, Scene GUID)")
    rep = 0
    for i, r in enumerate(legacy):
        if r[5] == "-":
            print(f"  row {i:2d} {r[0]}: no network in the legacy list (kept by hand, never followable)")
            continue
        d = by_pair.get((r[5], r[6]))
        if not d:
            print(f"  row {i:2d} {r[0]}: NOT FOUND as a (network, play fact) pair")
            ok = False
            continue
        diffs = []
        if d["play_name"] != r[7]:
            diffs.append(f"name {d['play_name']}")
        if str(d["persistent"]) != r[8]:
            diffs.append(f"persistent {d['persistent']}")
        if str(d["area"]) != r[4]:
            diffs.append(f"area {d['area']}")
        if d["scene"] != r[1]:
            diffs.append(f"Scene {d['scene']} (list {r[1]}; the list's column is kept)")
        if diffs:
            print(f"  row {i:2d} {r[0]}: pair found; differs: {', '.join(diffs)}")
        ok = ok and not [x for x in diffs if not x.startswith("Scene")]
        rep += 1
    nets = sum(1 for r in legacy if r[5] != "-")
    print(f"  {rep} of {nets} legacy rows with a network are scan pairs")
    ok = ok and rep == nets
    print("== root GUIDs in two classes (or two networks)")
    first = {}
    two = 0
    for r in roots:
        c = first.setdefault(r["guid"], r)
        if c["cls"] != r["cls"] or c["core"] != r["core"]:
            two += 1
            print(f"  {r['guid']} {r['name']}: {c['cls']} {c['core']} and {r['cls']} {r['core']}")
    print(f"  {two} (of {len(first)} roots; by class: {dict(Counter(r['cls'] for r in first.values()))})")
    ok = ok and two == 0
    print("== rows that share a network instance (WatchPlayFacts must keep one watch per row)")
    lines, new = merge_demo(out)
    by_net = {}
    for i, r in enumerate(lines):
        if r[5] != "-":
            by_net.setdefault(r[5], []).append(i)
    for net, ix in sorted(by_net.items()):
        if len(ix) > 1:
            print(f"  {net[:8]}: " + ", ".join(f"row {i} {lines[i][0]} ({lines[i][7]})" for i in ix))
    print("== story rows without a Scene GUID (never followable)")
    for i, r in enumerate(lines):
        if r[9] == "story" and r[5] != "-" and r[1] == "-":
            print(f"  row {i} {r[0]} ({r[7]})")

    def cand(title, setter):
        print(title)
        got = [(i, r) for i, r in enumerate(lines) if r[9] == "story" and r[11] == "walkin" and r[12] == "0" and r[13] == "0" and r[14] == setter]
        for i, r in got:
            print(f"  {'*' if int(r[10]) in STORY_PACK_MISSIONS else ' '} row {i:3d} {r[0]:<16} mission {r[10]:>5} area {r[4]:>4} {r[7]}  "
                  f"{STORY_PACK_MISSIONS.get(int(r[10]), '')}")
        print(f"  {len(got)} rows ({sum(1 for _i, r in got if int(r[10]) in STORY_PACK_MISSIONS)} in a story-pack mission, marked *)")
    cand("== H1/H3 candidates (strict): story, walk-in, no lead-in, not chained, play setter graph", "graph")
    cand("== H1 fallback candidates: story, walk-in, no lead-in, not chained, setter mixed (the mission graph and the trigger script)", "mixed")
    print("== story rows by trig / setter / lead-in / chain")
    c = Counter((r[11], r[14], r[12], r[13]) for r in lines if r[9] == "story")
    for k, v in sorted(c.items()):
        print(f"  trig {k[0]:<6} setter {k[1]:<7} leadin {k[2]} chain {k[3]}: {v}")
    print(f"rows: {len(lines)} ({len(new)} new); classes {dict(Counter(r[9] for r in lines))}")
    ok = check_stage0(s, out, roots) and ok
    print("CHECK " + ("PASSED" if ok else "FAILED"))
    return ok


# ---------------------------------------------------------------- the .inc

def c_str(s):
    assert all(32 <= ord(c) < 127 and c not in '"\\' for c in s), s
    return '"' + s + '"'


def c_guid(text):
    if text == "-":
        return ",".join(["0"] * 16)
    return ",".join(f"0x{b:02x}" for b in uuid.UUID(text).bytes_le)


def dash(s):
    return "" if s == "-" else s


def reviews(with_since=False):
    """demo-review.txt: play fact GUID (the root network's GUID for a row with no play fact) -> verdict; with_since: -> (verdict,
    since). 'ok4' / 'boss4' are 'ok' / 'boss' given in issue #2 r5 stage 0 h: the row binds only from cut_rows=4
    (kRowsReviewed), so cut_rows=3 keeps today's set."""
    path = os.path.join(TESTENV, FILES["review"])
    out = {}
    if not os.path.exists(path):
        return out
    for r in rows(path):
        assert len(r) >= 3 and guid_ok(r[0]) and (r[2] in REVIEWS or r[2] in ("ok4", "boss4")), r
        assert r[0] not in out, f"two review lines for {r[0]}"
        v, since = (REVIEWS[r[2][:-1]], 4) if r[2].endswith("4") else (REVIEWS[r[2]], 0)
        out[r[0]] = (v, since) if with_since else v
    return out


def crc32_mfacts(mf):
    """The mirror list's crc (storycat::MirrorListCrc; SCN1 FACTS carries it): zlib crc32 over each fact's 16 GUID bytes_le and
    its kind byte (0 bool, 1 int), in list order."""
    import zlib
    c = 0
    for g, kind in mf:
        c = zlib.crc32(uuid.UUID(g).bytes_le + bytes([kind]), c)
    return c & 0xFFFFFFFF


def to_inc():
    out = ["// Generated by tools/re/gen_story_catalogue.py from tools/testenv/cutscenes.txt, demo-scenes.txt, movies.txt, cut-roots.txt",
           "// and demo-review.txt. Do not edit: run `python -I tools/re/gen_story_catalogue.py`. Included by story_catalogue.hpp only.",
           "// ST_CUT(name, orders, episode, 16 guid bytes_le) / ST_DEMO(name, order, episode, area, play fact name, play fact persistent,",
           "//   class, mission, trig, leadin, chain, setter, review, room_parent, force_safe, since, scene guid, root network guid,",
           "//   play fact guid, AlreadyPlaying guid, allowed parent Scene guid) /",
           "// ST_MOVIE(name, orders, episode, guid) / ST_ROOT(name, class, mission, demo row, stop frame, guid) /",
           "// ST_MFACT(name, kind, class, rising, persistent, guid) / ST_MFOWN(fact, row) / ST_MFREAD(fact, row) / ST_MFCRC(crc)"]
    rev = reviews(with_since=True)
    counts = {}
    for k in ("cut", "demo", "movie", "root"):
        n = 0
        out.append(f"#ifdef ST_{k.upper()}")
        path = os.path.join(TESTENV, FILES[k])
        for r in (rows(path) if os.path.exists(path) else []):
            if k == "demo":
                r = (r + ["-", "-", "-", "0", "story", "0", "none", "0", "0", "unknown", "-", "0", "0", "-", "0"][max(0, len(r) - 5):])[:DEMO_COLS]
                net, play, pname, pers = r[5:9]
                cls, mis, trig, lead, chain, setter, already = r[9:16]
                room, safe, allowed, since = r[16:20]
                assert net == "-" or guid_ok(net), r
                assert play == "-" or guid_ok(play), r
                assert already == "-" or guid_ok(already), r
                assert allowed == "-" or guid_ok(allowed), r
                assert pers in ("0", "1") and lead in ("0", "1") and chain in ("0", "1") and room in ("0", "1") and safe in ("0", "1"), r
                key = play if play != "-" else net
                review, rsince = rev.get(key, (-1, 0)) if key != "-" else (-1, 0)
                since = max(int(since), rsince)
                out.append(f"ST_DEMO({c_str(r[0])}, {int(r[2])}, {c_str(dash(r[3]))}, {int(r[4])}, {c_str(dash(pname))}, {pers}, "
                           f"{DEMO_CLASSES.index(cls)}, {int(mis)}, {TRIGS.index(trig)}, {lead}, {chain}, {SETTERS.index(setter)}, {review}, "
                           f"{room}, {safe}, {since}, {c_guid(r[1])}, {c_guid(net)}, {c_guid(play)}, {c_guid(already)}, {c_guid(allowed)})")
            elif k == "root":
                assert guid_ok(r[0]), r
                out.append(f"ST_ROOT({c_str(r[1])}, {ROOT_CLASSES.index(r[3])}, {int(r[4])}, {int(r[5])}, {int(r[2])}, {c_guid(r[0])})")
            else:
                out.append(f"ST_{k.upper()}({c_str(r[0])}, {c_str(dash(r[2]))}, {c_str(dash(r[3]))}, {c_guid(r[1])})")
            n += 1
        out.append("#endif")
        counts[k] = n
    # the mirror allow-list (stage 0 d): facts, then (fact, row) pairs for its owner and reader rows, then the list crc
    path = os.path.join(TESTENV, FILES["mfact"])
    mf = list(rows(path)) if os.path.exists(path) else []
    out.append("#ifdef ST_MFACT")
    for r in mf:
        assert guid_ok(r[0]) and r[2] in ("bool", "int") and r[3] in MFACT_CLASSES and r[4] in ("0", "1") and r[5] in ("0", "1"), r
        out.append(f"ST_MFACT({c_str(r[1])}, {int(r[2] == 'int')}, {MFACT_CLASSES.index(r[3])}, {r[4]}, {r[5]}, {c_guid(r[0])})")
    out.append("#endif")
    for k, col in (("MFOWN", 6), ("MFREAD", 7)):
        out.append(f"#ifdef ST_{k}")
        for i, r in enumerate(mf):
            for row in ([] if r[col] == "-" else r[col].split(",")):
                out.append(f"ST_{k}({i}, {int(row)})")
        out.append("#endif")
    out.append("#ifdef ST_MFCRC")
    out.append(f"ST_MFCRC(0x{crc32_mfacts([(r[0], int(r[2] == 'int')) for r in mf]):08x}u)")
    out.append("#endif")
    counts["mfact"] = len(mf)
    out.append(f"// rows: {counts['cut']} cutscenes, {counts['demo']} demo scenes, {counts['movie']} movies, {counts['root']} cut roots, "
               f"{counts['mfact']} mirror facts")
    write_lines(INC, out)
    print(f"story_catalogue.inc: {counts}")


def opt(argv, name, default):
    return argv[argv.index(name) + 1] if name in argv else default


def main(argv):
    if len(argv) >= 2 and argv[0] == "--tsv":
        from_tsv(argv[1])
    elif argv and argv[0] in ("--scan", "--check"):
        cores = load_scan(opt(argv, "--game", DEFAULT_GAME), opt(argv, "--types", DEFAULT_TYPES), "--rescan" in argv)
        s, out, roots = analyse(cores)
        if not check(s, out, roots):
            print("the checks failed" + ("" if argv[0] == "--check" else ": nothing written"))
            return 1
        if argv[0] == "--check":
            return 0
        write_scan_outputs(s, out, roots)
    elif argv:
        print(__doc__)
        return 2
    to_inc()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
