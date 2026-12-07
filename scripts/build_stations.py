#!/usr/bin/env python3
"""
Download official Wiener Linien OGD CSVs and build data/stations.tsv
for the Öffimonitor firmware (LittleFS).

Format of data/stations.tsv (UTF-8, LF):
  # version=YYYY-MM-DD stops=N entries=M
  <stop_name>\t<line>\t<terminus>\t<rbl>\t<vtype>

Rules:
  - Only platforms with a numeric RBL_NUMMER (real-time monitor capable).
  - Terminus is resolved as the stop with maximum REIHENFOLGE for (FK_LINIEN_ID, RICHTUNG).
  - Arrival-only terminus rows (where stop is the last stop in that direction and not a loop)
    are omitted so users only pick actual departing platforms.
  - Deduplicated by (stop_name, line, rbl) keeping primary transit type.
  - Sorted alphabetically by stop_name (German-friendly), then line (U-Bahn, Tram, Bus, Night).
"""

import argparse
import csv
import datetime
import io
import os
import re
import urllib.request
from collections import defaultdict

URLS = {
    "haltestellen": "https://data.wien.gv.at/csv/wienerlinien-ogd-haltestellen.csv",
    "linien": "https://data.wien.gv.at/csv/wienerlinien-ogd-linien.csv",
    "steige": "https://data.wien.gv.at/csv/wienerlinien-ogd-steige.csv",
}


def fetch_text(url: str) -> str:
    req = urllib.request.Request(url, headers={"User-Agent": "Offimonitor/1.0"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        return resp.read().decode("utf-8-sig", errors="replace")


def clean_name(s: str) -> str:
    s = s.strip()
    # Remove trailing U/S/R/H interchange markers if present
    s = re.sub(r"(\s+[USRH])+\s*$", "", s).strip()
    return s


def line_sort_key(line: str, vtype: str):
    # U-Bahn first, then Tram/Badner Bahn, then Bus, then Night Bus
    if vtype == "ptMetro" or line.startswith("U"):
        prio = 0
    elif vtype in ("ptTram", "ptTramWLB", "ptBadner_Bahn"):
        prio = 1
    elif vtype in ("ptBusCity", "ptBusRegion"):
        prio = 2
    else:
        prio = 3
    m = re.match(r"^([A-Za-z]*)(\d+)(.*)$", line)
    if m:
        return (prio, m.group(1), int(m.group(2)), m.group(3))
    return (prio, line, 0, "")


def vtype_short(vtype: str) -> str:
    mapping = {
        "ptMetro": "U",
        "ptTram": "T",
        "ptTramWLB": "T",
        "ptBadner_Bahn": "T",
        "ptBusCity": "B",
        "ptBusRegion": "B",
        "ptBusNight": "N",
        "Pt_RufbusNacht": "N",
        "ptTrainS": "S",
    }
    return mapping.get(vtype, "B")


def fold_de(s: str) -> str:
    s = s.lower()
    for a, b in (("ä", "a"), ("ö", "o"), ("ü", "u"), ("ß", "ss")):
        s = s.replace(a, b)
    return s


def build(out_path: str, cache_dir: str | None = None):
    texts = {}
    for key, url in URLS.items():
        cached = os.path.join(cache_dir, f"{key}.csv") if cache_dir else None
        if cached and os.path.exists(cached):
            with open(cached, encoding="utf-8-sig") as f:
                texts[key] = f.read()
        else:
            texts[key] = fetch_text(url)
            if cached:
                os.makedirs(cache_dir, exist_ok=True)
                with open(cached, "w", encoding="utf-8") as f:
                    f.write(texts[key])

    stops = {}
    for r in csv.DictReader(io.StringIO(texts["haltestellen"]), delimiter=";"):
        sid = r.get("HALTESTELLEN_ID", "").strip()
        name = r.get("NAME", "").strip()
        if sid and name:
            stops[sid] = name

    lines = {}
    for r in csv.DictReader(io.StringIO(texts["linien"]), delimiter=";"):
        lid = r.get("LINIEN_ID", "").strip()
        name = r.get("BEZEICHNUNG", "").strip()
        vtype = r.get("VERKEHRSMITTEL", "").strip()
        if lid and name:
            lines[lid] = (name, vtype)

    raw_steige = []
    min_seq = {}
    max_seq = {}
    for r in csv.DictReader(io.StringIO(texts["steige"]), delimiter=";"):
        lid = r.get("FK_LINIEN_ID", "").strip()
        sid = r.get("FK_HALTESTELLEN_ID", "").strip()
        direction = r.get("RICHTUNG", "").strip()
        seq_str = r.get("REIHENFOLGE", "").strip()
        rbl_str = r.get("RBL_NUMMER", "").strip()
        seq = int(seq_str) if seq_str.isdigit() else 0
        key = (lid, direction)
        stop_name = stops.get(sid, "")
        if stop_name:
            if key not in min_seq or seq < min_seq[key][0]:
                min_seq[key] = (seq, stop_name)
            if key not in max_seq or seq > max_seq[key][0]:
                max_seq[key] = (seq, stop_name)
        if rbl_str.isdigit() and int(rbl_str) > 0 and sid in stops and lid in lines:
            raw_steige.append((sid, lid, direction, int(rbl_str), seq))

    # Deduplicate by (stop_name, line_name, rbl)
    entries = {}
    for sid, lid, direction, rbl, seq in raw_steige:
        stop_name = stops[sid]
        line_name, vtype = lines[lid]
        key = (lid, direction)
        max_s, terminus = max_seq.get(key, (0, ""))
        min_s, origin = min_seq.get(key, (0, ""))
        # Skip arrival-only last stop (unless loop where origin == terminus)
        if seq == max_s and terminus == stop_name and origin != terminus:
            continue
        term_clean = clean_name(terminus) if terminus else direction
        dedup_key = (stop_name, line_name, rbl)
        # Prefer non-Rufbus if duplicate
        if dedup_key not in entries or vtype != "Pt_RufbusNacht":
            entries[dedup_key] = (stop_name, line_name, term_clean, rbl, vtype)

    grouped = defaultdict(list)
    for item in entries.values():
        grouped[item[0]].append(item)

    sorted_stops = sorted(grouped.keys(), key=lambda s: (fold_de(s), s))
    out_lines = []
    for sname in sorted_stops:
        rows = sorted(grouped[sname], key=lambda x: (line_sort_key(x[1], x[4]), x[2], x[3]))
        for stop_name, line_name, term_clean, rbl, vtype in rows:
            # Sanitize tabs/newlines just in case
            sn = stop_name.replace("\t", " ").replace("\n", " ").strip()
            ln = line_name.replace("\t", " ").replace("\n", " ").strip()
            tm = term_clean.replace("\t", " ").replace("\n", " ").strip()
            out_lines.append(f"{sn}\t{ln}\t{tm}\t{rbl}\t{vtype_short(vtype)}\n")

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    today = datetime.date.today().isoformat()
    header = f"# version={today} stops={len(sorted_stops)} entries={len(out_lines)}\n"
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
        f.writelines(out_lines)

    size_kb = os.path.getsize(out_path) / 1024.0
    print(f"Wrote {out_path}: {len(sorted_stops)} stops, {len(out_lines)} platforms ({size_kb:.1f} KB)")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--out", default="data/stations.tsv")
    p.add_argument("--cache", default="/tmp/wl_check")
    args = p.parse_args()
    build(args.out, args.cache)
