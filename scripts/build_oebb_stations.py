#!/usr/bin/env python3
"""
Build and optionally live-verify data/oebb_stations.tsv for the Öffimonitor firmware.

Format of data/oebb_stations.tsv (UTF-8, LF):
  # version=YYYY-MM-DD stops=N entries=M
  <stop_name>\t<line_badge>\t<direction_label>\t<eva_id>\t<dir_eva_id>\t<products_mask>\t<vtype>

Columns:
  - stop_name:       Station name aligned with Wiener Linien stations.tsv where a stop shares the name
                     (e.g. "Liesing", "Meidling", "Praterstern", "Wien Mitte-Landstraße") so users
                     find ÖBB trains and Wiener Linien buses/trams/U-Bahn under one unified stop.
  - line_badge:      Compact badge text on the E-Ink display ("S" for S-Bahn + REX/R/CJX combined,
                     "ÖBB" for all trains including Railjet/ICE/IC/EC/NJ/Westbahn).
  - direction_label: Clean corridor / destination label (e.g. "Meidling / Wien Hbf",
                     "Mödling / Wr. Neustadt", "Alle Züge").
  - eva_id:          ÖBB Scotty HAFAS EVA ID for the station.
  - dir_eva_id:      Optional ÖBB Scotty dirInput EVA ID for server-side corridor direction filtering
                     (0 = all departures without direction filter).
  - products_mask:   13-bit HAFAS productsFilter string:
                       "0000110000000" = S-Bahn + REX/R/CJX (combined regional & S-Bahn)
                       "1111110000000" = All ÖBB rail (RJ/RJX/ICE/IC/EC/D/NJ/REX/R/CJX/S-Bahn)
  - vtype:           'S' (S-Bahn / Regional) or 'Z' (ÖBB all trains / long-distance).
"""

import argparse
import concurrent.futures
import datetime
import html
import os
import re
import sys
import urllib.request
from collections import defaultdict

MASK_S_REX = "0000110000000"
MASK_ALL_RAIL = "1111110000000"

# Key ÖBB EVA IDs (verified against fahrplan.oebb.at)
EVA_LIESING = 1192301
EVA_ATZGERSDORF = 1192304
EVA_HETZENDORF = 1191202
EVA_MEIDLING = 1191201
EVA_MATZLEINSDORFER = 1290501
EVA_WIEN_HBF = 1290401
EVA_QUARTIER_BELVEDERE = 8101473
EVA_RENNWEG = 1290303
EVA_WIEN_MITTE = 1290302
EVA_PRATERSTERN = 1290201
EVA_TRAISENGASSE = 1292002
EVA_HANDELSKAI = 1292001
EVA_FLORIDSDORF = 1192101
EVA_SIEMENSSTRASSE = 1292105
EVA_LEOPOLDAU = 1292103
EVA_SUESSENBRUNN = 1292203
EVA_BRUENNER_STRASSE = 1292106
EVA_JEDLERSDORF = 1192103
EVA_STREBERSDORF = 1192102

EVA_ST_MARX = 1190302
EVA_GEISELBERGSTRASSE = 1291104
EVA_ZENTRALFRIEDHOF = 1291105
EVA_KAISEREBERSDORF = 1191103

EVA_GRILLGASSE = 1291106
EVA_SIMMERING = 1291103
EVA_HAIDESTRASSE = 1291102
EVA_PRATERKAI = 1290202
EVA_STADLAU = 1192208
EVA_ERZHERZOG_KARL = 1292206
EVA_HIRSCHSTETTEN = 1192203
EVA_ASPERN_NORD = 1292207

EVA_WESTBAHNHOF = 1291501
EVA_PENZING = 1191406
EVA_HUETTELDORF = 1191401
EVA_WOLF_IN_DER_AU = 1291405
EVA_HADERSDORF = 1191402
EVA_WEIDLINGAU = 1191403

EVA_BREITENSEE = 1191404
EVA_OTTAKRING = 1191601
EVA_HERNALS = 1191701
EVA_GERSTHOF = 1191801
EVA_KROTTENBACHSTRASSE = 1291902
EVA_OBERDOEBLING = 1291904
EVA_HEILIGENSTADT = 1191901

EVA_SPITTELAU = 1290901
EVA_FRANZ_JOSEFS_BF = 8100446
EVA_NUSSDORF = 1291901

EVA_SPEISING = 1191303
EVA_BLUMENTAL = 1292302
EVA_ACHAU = 1231707

# Vienna S-Bahn Umland & key hubs
EVA_KLEDERING = 1232407
EVA_SCHWECHAT = 1232417
EVA_FLUGHAFEN_WIEN = 1193001
EVA_PERCHTOLDSDORF = 1231702
EVA_BRUNN_MARIA_ENZERSDORF = 1231703
EVA_MOEDLING = 1231701
EVA_BADEN = 1230601
EVA_WR_NEUSTADT = 8100516
EVA_KLOSTERNEUBURG_WEIDLING = 1232413
EVA_KLOSTERNEUBURG_KIERLING = 1232414
EVA_UNTERPURKERSDORF = 1132456
EVA_PURKERSDORF_ZENTRUM = 1232402
EVA_ST_POELTEN = 8100008
EVA_KORNEUBURG = 1231203
EVA_STOCKERAU = 1231205
EVA_GERASDORF = 1232410
EVA_WOLKERSDORF = 1231601
EVA_GAENSERNDORF = 1230807
EVA_BRUCK_LEITHA = 1230712

# Entries: (stop_name, badge, direction_label, eva_id, dir_eva_id, products_mask, vtype)
# Note: dir_eva_id uses the nearest major hub/node on that corridor so both S-Bahn and REX/R
# (and short-turns / Stammstrecke detours) are reliably matched.
STATIONS = [
    # --- Südbahn (Wien Süd & Umland) ---
    ("Liesing", "S", "Meidling / Wien Hbf", EVA_LIESING, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Liesing", "S", "Mödling / Wr. Neustadt", EVA_LIESING, EVA_MOEDLING, MASK_S_REX, "S"),

    ("Atzgersdorf", "S", "Meidling / Wien Hbf", EVA_ATZGERSDORF, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Atzgersdorf", "S", "Liesing / Mödling", EVA_ATZGERSDORF, EVA_LIESING, MASK_S_REX, "S"),

    ("Hetzendorf", "S", "Meidling / Wien Hbf", EVA_HETZENDORF, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Hetzendorf", "S", "Liesing / Mödling", EVA_HETZENDORF, EVA_LIESING, MASK_S_REX, "S"),

    ("Perchtoldsdorf", "S", "Liesing / Meidling", EVA_PERCHTOLDSDORF, EVA_LIESING, MASK_S_REX, "S"),
    ("Perchtoldsdorf", "S", "Mödling / Wr. Neustadt", EVA_PERCHTOLDSDORF, EVA_MOEDLING, MASK_S_REX, "S"),

    ("Brunn-Maria Enzersdorf", "S", "Liesing / Meidling", EVA_BRUNN_MARIA_ENZERSDORF, EVA_LIESING, MASK_S_REX, "S"),
    ("Brunn-Maria Enzersdorf", "S", "Mödling / Wr. Neustadt", EVA_BRUNN_MARIA_ENZERSDORF, EVA_MOEDLING, MASK_S_REX, "S"),

    ("Mödling", "S", "Liesing / Wien Meidling", EVA_MOEDLING, EVA_LIESING, MASK_S_REX, "S"),
    ("Mödling", "S", "Baden / Wr. Neustadt", EVA_MOEDLING, EVA_BADEN, MASK_S_REX, "S"),
    ("Mödling", "ÖBB", "Alle Züge", EVA_MOEDLING, 0, MASK_ALL_RAIL, "Z"),

    ("Baden", "S", "Mödling / Wien Meidling", EVA_BADEN, EVA_MOEDLING, MASK_S_REX, "S"),
    ("Baden", "S", "Wr. Neustadt", EVA_BADEN, EVA_WR_NEUSTADT, MASK_S_REX, "S"),
    ("Baden", "ÖBB", "Alle Züge", EVA_BADEN, 0, MASK_ALL_RAIL, "Z"),

    ("Wr. Neustadt Hbf", "S", "Baden / Wien", EVA_WR_NEUSTADT, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Wr. Neustadt Hbf", "ÖBB", "Alle Züge", EVA_WR_NEUSTADT, 0, MASK_ALL_RAIL, "Z"),

    # --- Stammstrecke & Zentrale Knoten ---
    ("Meidling", "S", "Wien Hbf / Nord", EVA_MEIDLING, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Meidling", "S", "Liesing / Mödling", EVA_MEIDLING, EVA_LIESING, MASK_S_REX, "S"),
    ("Meidling", "S", "Hütteldorf (S80)", EVA_MEIDLING, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Meidling", "ÖBB", "Alle Züge", EVA_MEIDLING, 0, MASK_ALL_RAIL, "Z"),

    ("Matzleinsdorfer Platz", "S", "Wien Hbf / Nord", EVA_MATZLEINSDORFER, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Matzleinsdorfer Platz", "S", "Meidling / Süd", EVA_MATZLEINSDORFER, EVA_MEIDLING, MASK_S_REX, "S"),

    ("Hauptbahnhof", "S", "Meidling / Liesing", EVA_WIEN_HBF, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Hauptbahnhof", "S", "Aspern Nord (S80/REX)", EVA_WIEN_HBF, EVA_STADLAU, MASK_S_REX, "S"),
    ("Hauptbahnhof", "S", "Flughafen Wien", EVA_WIEN_HBF, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),
    ("Hauptbahnhof", "S", "Bruck/Leitha (S60/REX)", EVA_WIEN_HBF, EVA_BRUCK_LEITHA, MASK_S_REX, "S"),
    ("Hauptbahnhof", "S", "Floridsdorf / Nord", EVA_WIEN_HBF, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Hauptbahnhof", "ÖBB", "Alle Züge", EVA_WIEN_HBF, 0, MASK_ALL_RAIL, "Z"),

    ("Quartier Belvedere", "S", "Wien Mitte / Floridsdorf", EVA_QUARTIER_BELVEDERE, EVA_WIEN_MITTE, MASK_S_REX, "S"),
    ("Quartier Belvedere", "S", "Wien Hbf / Meidling", EVA_QUARTIER_BELVEDERE, EVA_WIEN_HBF, MASK_S_REX, "S"),

    ("Rennweg", "S", "Wien Mitte / Floridsdorf", EVA_RENNWEG, EVA_WIEN_MITTE, MASK_S_REX, "S"),
    ("Rennweg", "S", "Wien Hbf / Meidling", EVA_RENNWEG, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Rennweg", "S", "Flughafen Wien (S7)", EVA_RENNWEG, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Wien Mitte-Landstraße", "S", "Praterstern / Floridsdorf", EVA_WIEN_MITTE, EVA_PRATERSTERN, MASK_S_REX, "S"),
    ("Wien Mitte-Landstraße", "S", "Wien Hbf / Meidling", EVA_WIEN_MITTE, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Wien Mitte-Landstraße", "S", "Flughafen Wien (S7)", EVA_WIEN_MITTE, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),
    ("Wien Mitte-Landstraße", "ÖBB", "Alle Züge", EVA_WIEN_MITTE, 0, MASK_ALL_RAIL, "Z"),

    ("Praterstern", "S", "Floridsdorf / Nord", EVA_PRATERSTERN, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Praterstern", "S", "Wien Mitte / Meidling", EVA_PRATERSTERN, EVA_WIEN_MITTE, MASK_S_REX, "S"),
    ("Praterstern", "ÖBB", "Alle Züge", EVA_PRATERSTERN, 0, MASK_ALL_RAIL, "Z"),

    ("Traisengasse", "S", "Floridsdorf / Nord", EVA_TRAISENGASSE, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Traisengasse", "S", "Praterstern / Wien Mitte", EVA_TRAISENGASSE, EVA_PRATERSTERN, MASK_S_REX, "S"),

    ("Handelskai", "S", "Floridsdorf / Nord", EVA_HANDELSKAI, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Handelskai", "S", "Praterstern / Wien Mitte", EVA_HANDELSKAI, EVA_PRATERSTERN, MASK_S_REX, "S"),
    ("Handelskai", "S", "Heiligenstadt / Hütteldorf (S45)", EVA_HANDELSKAI, EVA_HEILIGENSTADT, MASK_S_REX, "S"),

    ("Floridsdorf", "S", "Praterstern / Wien Mitte", EVA_FLORIDSDORF, EVA_PRATERSTERN, MASK_S_REX, "S"),
    ("Floridsdorf", "S", "Leopoldau / Gänserndorf", EVA_FLORIDSDORF, EVA_LEOPOLDAU, MASK_S_REX, "S"),
    ("Floridsdorf", "S", "Korneuburg / Stockerau", EVA_FLORIDSDORF, EVA_KORNEUBURG, MASK_S_REX, "S"),
    ("Floridsdorf", "ÖBB", "Alle Züge", EVA_FLORIDSDORF, 0, MASK_ALL_RAIL, "Z"),

    # --- Nordbahn & Laaer Ostbahn ---
    ("Siemensstraße", "S", "Floridsdorf / Praterstern", EVA_SIEMENSSTRASSE, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Siemensstraße", "S", "Leopoldau / Nord", EVA_SIEMENSSTRASSE, EVA_LEOPOLDAU, MASK_S_REX, "S"),

    ("Leopoldau", "S", "Floridsdorf / Praterstern", EVA_LEOPOLDAU, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Leopoldau", "S", "Süßenbrunn / Gänserndorf", EVA_LEOPOLDAU, EVA_GAENSERNDORF, MASK_S_REX, "S"),
    ("Leopoldau", "S", "Gerasdorf / Wolkersdorf", EVA_LEOPOLDAU, EVA_WOLKERSDORF, MASK_S_REX, "S"),

    ("Süßenbrunn", "S", "Leopoldau / Floridsdorf", EVA_SUESSENBRUNN, EVA_LEOPOLDAU, MASK_S_REX, "S"),
    ("Süßenbrunn", "S", "Gänserndorf", EVA_SUESSENBRUNN, EVA_GAENSERNDORF, MASK_S_REX, "S"),

    ("Gerasdorf", "S", "Leopoldau / Floridsdorf", EVA_GERASDORF, EVA_LEOPOLDAU, MASK_S_REX, "S"),
    ("Gerasdorf", "S", "Wolkersdorf / Mistelbach", EVA_GERASDORF, EVA_WOLKERSDORF, MASK_S_REX, "S"),

    ("Wolkersdorf", "S", "Floridsdorf / Wien", EVA_WOLKERSDORF, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Wolkersdorf", "ÖBB", "Alle Züge", EVA_WOLKERSDORF, 0, MASK_ALL_RAIL, "Z"),

    ("Gänserndorf", "S", "Floridsdorf / Wien", EVA_GAENSERNDORF, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Gänserndorf", "ÖBB", "Alle Züge", EVA_GAENSERNDORF, 0, MASK_ALL_RAIL, "Z"),

    # --- Nordwestbahn (S3/S4/REX3) ---
    ("Brünner Straße", "S", "Floridsdorf / Praterstern", EVA_BRUENNER_STRASSE, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Brünner Straße", "S", "Korneuburg / Stockerau", EVA_BRUENNER_STRASSE, EVA_KORNEUBURG, MASK_S_REX, "S"),

    ("Jedlersdorf", "S", "Floridsdorf / Praterstern", EVA_JEDLERSDORF, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Jedlersdorf", "S", "Korneuburg / Stockerau", EVA_JEDLERSDORF, EVA_KORNEUBURG, MASK_S_REX, "S"),

    ("Strebersdorf", "S", "Floridsdorf / Praterstern", EVA_STREBERSDORF, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Strebersdorf", "S", "Korneuburg / Stockerau", EVA_STREBERSDORF, EVA_KORNEUBURG, MASK_S_REX, "S"),

    ("Korneuburg", "S", "Floridsdorf / Wien", EVA_KORNEUBURG, EVA_FLORIDSDORF, MASK_S_REX, "S"),
    ("Korneuburg", "S", "Stockerau / Hollabrunn", EVA_KORNEUBURG, EVA_STOCKERAU, MASK_S_REX, "S"),

    ("Stockerau", "S", "Korneuburg / Wien", EVA_STOCKERAU, EVA_KORNEUBURG, MASK_S_REX, "S"),
    ("Stockerau", "ÖBB", "Alle Züge", EVA_STOCKERAU, 0, MASK_ALL_RAIL, "Z"),

    # --- S7 Flughafenschnellbahn ---
    ("St. Marx", "S", "Wien Mitte / Floridsdorf", EVA_ST_MARX, EVA_WIEN_MITTE, MASK_S_REX, "S"),
    ("St. Marx", "S", "Flughafen Wien / Wolfsthal", EVA_ST_MARX, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Geiselbergstraße", "S", "St. Marx / Wien Mitte", EVA_GEISELBERGSTRASSE, EVA_ST_MARX, MASK_S_REX, "S"),
    ("Geiselbergstraße", "S", "Flughafen Wien / Wolfsthal", EVA_GEISELBERGSTRASSE, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Zentralfriedhof Bahnhof", "S", "St. Marx / Wien Mitte", EVA_ZENTRALFRIEDHOF, EVA_ST_MARX, MASK_S_REX, "S"),
    ("Zentralfriedhof Bahnhof", "S", "Flughafen Wien / Wolfsthal", EVA_ZENTRALFRIEDHOF, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Kaiserebersdorf", "S", "St. Marx / Wien Mitte", EVA_KAISEREBERSDORF, EVA_ST_MARX, MASK_S_REX, "S"),
    ("Kaiserebersdorf", "S", "Flughafen Wien / Wolfsthal", EVA_KAISEREBERSDORF, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Schwechat Bahnhof", "S", "St. Marx / Wien Mitte", EVA_SCHWECHAT, EVA_ST_MARX, MASK_S_REX, "S"),
    ("Schwechat Bahnhof", "S", "Flughafen Wien / Wolfsthal", EVA_SCHWECHAT, EVA_FLUGHAFEN_WIEN, MASK_S_REX, "S"),

    ("Flughafen Wien", "S", "Wien Hbf / Meidling", EVA_FLUGHAFEN_WIEN, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Flughafen Wien", "S", "St. Marx / Wien Mitte (S7)", EVA_FLUGHAFEN_WIEN, EVA_ST_MARX, MASK_S_REX, "S"),
    ("Flughafen Wien", "ÖBB", "Alle Züge", EVA_FLUGHAFEN_WIEN, 0, MASK_ALL_RAIL, "Z"),

    # --- S80 & Ostbahn / Marchegger Ostbahn ---
    ("Simmering", "S", "Wien Hbf / Meidling", EVA_SIMMERING, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Simmering", "S", "Stadlau / Aspern Nord", EVA_SIMMERING, EVA_STADLAU, MASK_S_REX, "S"),

    ("Haidestraße", "S", "Wien Hbf / Meidling", EVA_HAIDESTRASSE, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Haidestraße", "S", "Stadlau / Aspern Nord", EVA_HAIDESTRASSE, EVA_STADLAU, MASK_S_REX, "S"),

    ("Praterkai", "S", "Wien Hbf / Meidling", EVA_PRATERKAI, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Praterkai", "S", "Stadlau / Aspern Nord", EVA_PRATERKAI, EVA_STADLAU, MASK_S_REX, "S"),

    ("Stadlau", "S", "Wien Hbf / Meidling", EVA_STADLAU, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Stadlau", "S", "Aspern Nord / Marchegg", EVA_STADLAU, EVA_ASPERN_NORD, MASK_S_REX, "S"),

    ("Erzherzog-Karl-Straße", "S", "Stadlau / Wien Hbf", EVA_ERZHERZOG_KARL, EVA_STADLAU, MASK_S_REX, "S"),
    ("Erzherzog-Karl-Straße", "S", "Aspern Nord / Marchegg", EVA_ERZHERZOG_KARL, EVA_ASPERN_NORD, MASK_S_REX, "S"),

    ("Hirschstetten", "S", "Stadlau / Wien Hbf", EVA_HIRSCHSTETTEN, EVA_STADLAU, MASK_S_REX, "S"),
    ("Hirschstetten", "S", "Aspern Nord", EVA_HIRSCHSTETTEN, EVA_ASPERN_NORD, MASK_S_REX, "S"),

    ("Aspern Nord", "S", "Stadlau / Wien Hbf", EVA_ASPERN_NORD, EVA_STADLAU, MASK_S_REX, "S"),
    ("Aspern Nord", "ÖBB", "Alle Züge", EVA_ASPERN_NORD, 0, MASK_ALL_RAIL, "Z"),

    ("Speising", "S", "Meidling / Wien Hbf", EVA_SPEISING, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Speising", "S", "Hütteldorf", EVA_SPEISING, EVA_HUETTELDORF, MASK_S_REX, "S"),

    # --- S60 / Ostbahn Süd & Pottendorfer Linie ---
    ("Grillgasse", "S", "Wien Hbf / Meidling", EVA_GRILLGASSE, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Grillgasse", "S", "Bruck/Leitha", EVA_GRILLGASSE, EVA_BRUCK_LEITHA, MASK_S_REX, "S"),

    ("Kledering Bahnhof", "S", "Wien Hbf / Meidling", EVA_KLEDERING, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Kledering Bahnhof", "S", "Bruck/Leitha", EVA_KLEDERING, EVA_BRUCK_LEITHA, MASK_S_REX, "S"),

    ("Blumental", "S", "Meidling / Wien Hbf", EVA_BLUMENTAL, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Blumental", "S", "Wampersdorf / Wr. Neustadt", EVA_BLUMENTAL, EVA_ACHAU, MASK_S_REX, "S"),

    ("Bruck/Leitha", "S", "Wien Hbf", EVA_BRUCK_LEITHA, EVA_WIEN_HBF, MASK_S_REX, "S"),
    ("Bruck/Leitha", "ÖBB", "Alle Züge", EVA_BRUCK_LEITHA, 0, MASK_ALL_RAIL, "Z"),

    # --- S50 Westbahn ---
    ("Westbahnhof", "S", "Hütteldorf / Purkersdorf", EVA_WESTBAHNHOF, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Westbahnhof", "ÖBB", "Alle Züge", EVA_WESTBAHNHOF, 0, MASK_ALL_RAIL, "Z"),

    ("Penzing", "S", "Westbahnhof", EVA_PENZING, EVA_WESTBAHNHOF, MASK_S_REX, "S"),
    ("Penzing", "S", "Hütteldorf / Purkersdorf", EVA_PENZING, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Penzing", "S", "Handelskai (S45)", EVA_PENZING, EVA_HANDELSKAI, MASK_S_REX, "S"),

    ("Hütteldorf", "S", "Westbahnhof", EVA_HUETTELDORF, EVA_WESTBAHNHOF, MASK_S_REX, "S"),
    ("Hütteldorf", "S", "Purkersdorf / St. Pölten", EVA_HUETTELDORF, EVA_PURKERSDORF_ZENTRUM, MASK_S_REX, "S"),
    ("Hütteldorf", "S", "Handelskai (S45)", EVA_HUETTELDORF, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Hütteldorf", "S", "Meidling / Wien Hbf (S80)", EVA_HUETTELDORF, EVA_MEIDLING, MASK_S_REX, "S"),
    ("Hütteldorf", "ÖBB", "Alle Züge", EVA_HUETTELDORF, 0, MASK_ALL_RAIL, "Z"),

    ("Wolf in der Au", "S", "Hütteldorf / Westbahnhof", EVA_WOLF_IN_DER_AU, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Wolf in der Au", "S", "Purkersdorf / Neulengbach", EVA_WOLF_IN_DER_AU, EVA_UNTERPURKERSDORF, MASK_S_REX, "S"),

    ("Hadersdorf", "S", "Hütteldorf / Westbahnhof", EVA_HADERSDORF, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Hadersdorf", "S", "Purkersdorf / Neulengbach", EVA_HADERSDORF, EVA_UNTERPURKERSDORF, MASK_S_REX, "S"),

    ("Weidlingau Bahnhof", "S", "Hütteldorf / Westbahnhof", EVA_WEIDLINGAU, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Weidlingau Bahnhof", "S", "Purkersdorf / Neulengbach", EVA_WEIDLINGAU, EVA_UNTERPURKERSDORF, MASK_S_REX, "S"),

    ("Unterpurkersdorf Bahnhof", "S", "Hütteldorf / Westbahnhof", EVA_UNTERPURKERSDORF, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Unterpurkersdorf Bahnhof", "S", "Purkersdorf / Neulengbach", EVA_UNTERPURKERSDORF, EVA_PURKERSDORF_ZENTRUM, MASK_S_REX, "S"),

    ("Purkersdorf Zentrum Bahnhof", "S", "Hütteldorf / Westbahnhof", EVA_PURKERSDORF_ZENTRUM, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Purkersdorf Zentrum Bahnhof", "S", "St. Pölten / Neulengbach", EVA_PURKERSDORF_ZENTRUM, EVA_ST_POELTEN, MASK_S_REX, "S"),

    ("St. Pölten Hbf", "S", "Wien Westbahnhof / Hbf", EVA_ST_POELTEN, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("St. Pölten Hbf", "ÖBB", "Alle Züge", EVA_ST_POELTEN, 0, MASK_ALL_RAIL, "Z"),

    # --- S45 Vorortelinie ---
    ("Breitensee", "S", "Handelskai (S45)", EVA_BREITENSEE, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Breitensee", "S", "Hütteldorf (S45)", EVA_BREITENSEE, EVA_HUETTELDORF, MASK_S_REX, "S"),

    ("Ottakring", "S", "Handelskai (S45)", EVA_OTTAKRING, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Ottakring", "S", "Hütteldorf (S45)", EVA_OTTAKRING, EVA_HUETTELDORF, MASK_S_REX, "S"),

    ("Hernals", "S", "Handelskai (S45)", EVA_HERNALS, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Hernals", "S", "Hütteldorf (S45)", EVA_HERNALS, EVA_HUETTELDORF, MASK_S_REX, "S"),

    ("Gersthof", "S", "Handelskai (S45)", EVA_GERSTHOF, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Gersthof", "S", "Hütteldorf (S45)", EVA_GERSTHOF, EVA_HUETTELDORF, MASK_S_REX, "S"),

    ("Krottenbachstraße", "S", "Handelskai (S45)", EVA_KROTTENBACHSTRASSE, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Krottenbachstraße", "S", "Hütteldorf (S45)", EVA_KROTTENBACHSTRASSE, EVA_HUETTELDORF, MASK_S_REX, "S"),

    ("Oberdöbling", "S", "Handelskai (S45)", EVA_OBERDOEBLING, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Oberdöbling", "S", "Hütteldorf (S45)", EVA_OBERDOEBLING, EVA_HUETTELDORF, MASK_S_REX, "S"),

    # --- S40 / REX4 Franz-Josefs-Bahn & Heiligenstadt ---
    ("Heiligenstadt", "S", "Handelskai (S45)", EVA_HEILIGENSTADT, EVA_HANDELSKAI, MASK_S_REX, "S"),
    ("Heiligenstadt", "S", "Hütteldorf (S45)", EVA_HEILIGENSTADT, EVA_HUETTELDORF, MASK_S_REX, "S"),
    ("Heiligenstadt", "S", "Franz-Josefs-Bf", EVA_HEILIGENSTADT, EVA_FRANZ_JOSEFS_BF, MASK_S_REX, "S"),
    ("Heiligenstadt", "S", "Klosterneuburg / Tulln", EVA_HEILIGENSTADT, EVA_KLOSTERNEUBURG_KIERLING, MASK_S_REX, "S"),

    ("Spittelau", "S", "Franz-Josefs-Bf", EVA_SPITTELAU, EVA_FRANZ_JOSEFS_BF, MASK_S_REX, "S"),
    ("Spittelau", "S", "Klosterneuburg / Tulln", EVA_SPITTELAU, EVA_KLOSTERNEUBURG_KIERLING, MASK_S_REX, "S"),

    ("Franz-Josefs-Bahnhof", "S", "Heiligenstadt / Tulln", EVA_FRANZ_JOSEFS_BF, EVA_HEILIGENSTADT, MASK_S_REX, "S"),
    ("Franz-Josefs-Bahnhof", "ÖBB", "Alle Züge", EVA_FRANZ_JOSEFS_BF, 0, MASK_ALL_RAIL, "Z"),

    ("Nußdorf", "S", "Franz-Josefs-Bf", EVA_NUSSDORF, EVA_FRANZ_JOSEFS_BF, MASK_S_REX, "S"),
    ("Nußdorf", "S", "Klosterneuburg / Tulln", EVA_NUSSDORF, EVA_KLOSTERNEUBURG_KIERLING, MASK_S_REX, "S"),

    ("Klosterneuburg-Weidling", "S", "Heiligenstadt / Wien", EVA_KLOSTERNEUBURG_WEIDLING, EVA_HEILIGENSTADT, MASK_S_REX, "S"),
    ("Klosterneuburg-Weidling", "S", "Kierling / Tulln", EVA_KLOSTERNEUBURG_WEIDLING, EVA_KLOSTERNEUBURG_KIERLING, MASK_S_REX, "S"),

    ("Klosterneuburg-Kierling", "S", "Heiligenstadt / Wien", EVA_KLOSTERNEUBURG_KIERLING, EVA_HEILIGENSTADT, MASK_S_REX, "S"),
    ("Klosterneuburg-Kierling", "ÖBB", "Alle Züge", EVA_KLOSTERNEUBURG_KIERLING, 0, MASK_ALL_RAIL, "Z"),
]


def fold_de(s: str) -> str:
    s = s.lower()
    for a, b in (("ä", "a"), ("ö", "o"), ("ü", "u"), ("ß", "ss")):
        s = s.replace(a, b)
    return s


def verify_entry(entry):
    stop_name, badge, direction, eva_id, dir_eva, mask, vtype = entry
    d = f"&dirInput={dir_eva}" if dir_eva else ""
    url = (
        "https://fahrplan.oebb.at/bin/stboard.exe/dn"
        "?L=vs_scotty.vs_liveticker&tickerID=dep&start=yes&eqstops=no"
        f"&evaId={eva_id}{d}&maxJourneys=4&additionalTime=0"
        f"&productsFilter={mask}&boardType=dep&outputMode=tickerDataOnly"
    )
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "Offimonitor/1.1"})
        raw = urllib.request.urlopen(req, timeout=10).read().decode("utf-8", errors="replace")
        sname_m = re.search(r'"stationName":"([^"]*)"', raw)
        sname = html.unescape(sname_m.group(1)) if sname_m else ""
        trains = re.findall(r'"pr":"([^"]+)","st":"([^"]+)"', raw)
        trains = [(html.unescape(p), html.unescape(t)) for p, t in trains[:3]]
        return (entry, sname, len(trains), trains, None)
    except Exception as e:
        return (entry, "", 0, [], str(e))


def build(out_path: str, verify: bool = False, version_date: str | None = None):
    # Ensure no duplicate selection keys (stop_name, badge, eva_id, dir_eva_id, products_mask)
    seen_keys = set()
    for row in STATIONS:
        key = (row[0], row[1], row[3], row[4], row[5])
        if key in seen_keys:
            raise ValueError(f"Duplicate ÖBB station key: {key}")
        seen_keys.add(key)

    err_count = 0
    if verify:
        print(f"Live-verifying {len(STATIONS)} ÖBB entries against fahrplan.oebb.at...")
        zero_count = 0
        with concurrent.futures.ThreadPoolExecutor(max_workers=6) as ex:
            for entry, sname, cnt, trains, err in ex.map(verify_entry, STATIONS):
                stop_name, badge, direction, eva_id, dir_eva, mask, vtype = entry
                if err:
                    err_count += 1
                    print(f"  [ERR]  {stop_name:28s} | {direction:30s} | eva={eva_id} dir={dir_eva} -> {err}")
                elif cnt == 0:
                    zero_count += 1
                    print(f"  [ZERO] {stop_name:28s} | {direction:30s} | eva={eva_id} ({sname}) dir={dir_eva}")
                else:
                    sample = ", ".join(f"{p}->{t}" for p, t in trains[:2])
                    print(f"  [OK]   {stop_name:28s} | {direction:30s} | {sname} | {sample}")
        print(f"Verification summary: {len(STATIONS)} entries, {zero_count} empty, {err_count} errors")

    grouped = defaultdict(list)
    for row in STATIONS:
        grouped[row[0]].append(row)

    sorted_stops = sorted(grouped.keys(), key=lambda s: (fold_de(s), s))
    out_lines = []
    for sname in sorted_stops:
        for stop_name, badge, direction, eva_id, dir_eva, mask, vtype in grouped[sname]:
            sn = stop_name.replace("\t", " ").replace("\n", " ").strip()
            bd = badge.replace("\t", " ").replace("\n", " ").strip()
            dr = direction.replace("\t", " ").replace("\n", " ").strip()
            out_lines.append(f"{sn}\t{bd}\t{dr}\t{eva_id}\t{dir_eva}\t{mask}\t{vtype}\n")

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    ver = version_date or datetime.date.today().isoformat()
    header = f"# version={ver} stops={len(sorted_stops)} entries={len(out_lines)}\n"
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
        f.writelines(out_lines)

    size_kb = os.path.getsize(out_path) / 1024.0
    print(f"Wrote {out_path}: {len(sorted_stops)} stops, {len(out_lines)} ÖBB entries ({size_kb:.1f} KB)")
    if verify and err_count > 0:
        sys.exit(1)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--out", default="data/oebb_stations.tsv")
    p.add_argument("--verify", action="store_true")
    p.add_argument("--date", default=None, help="Explicit YYYY-MM-DD version header for reproducible builds")
    args = p.parse_args()
    build(args.out, args.verify, args.date)
