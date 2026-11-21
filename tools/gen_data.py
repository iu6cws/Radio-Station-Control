"""Genera include/map_data.h (le coste del mondo) e include/dxcc_data.h (paesi DXCC da cty.dat).
Uso: python3 tools/gen_data.py <ne_110m_land.geojson> <cty.dat>
  ne_110m_land.geojson : Natural Earth 1:110m land (dominio pubblico)
  cty.dat              : elenco dei paesi di country-files.com (AD1C)
Serve solo per rigenerare i due file .h (ad esempio dopo un aggiornamento di cty.dat).
"""
import json, sys, os, unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
INC = os.path.join(HERE, '..', 'include')

# Prefissi scritti sulla mappa (gli altri paesi si trovano toccando la mappa)
LABELS = ['K', 'VE', 'XE', 'KL', 'KH6', 'CM', 'YV', 'HK', 'PY', 'LU', 'CE', 'OA',
          'G', 'EA', 'CT', 'TF', 'OX', 'LA', 'UA', 'UA9', 'JA', 'BY', 'HL', 'VU', 'YB',
          'VK', 'ZL', 'ZS', '5Z', 'CN', 'SU', '4X', 'A6', 'EP', 'UN', 'HS', 'DU',
          'KH2', '9M2', 'EA8', 'TZ', '5N', 'D2', 'FO', 'FK', 'P2', '3B8', 'VP8']


def ascii(s):
    return unicodedata.normalize('NFKD', s).encode('ascii', 'ignore').decode().replace('"', "'")


def land(path):
    gj = json.load(open(path, encoding='utf-8'))
    rings = []
    for f in gj['features']:
        g = f['geometry']
        polys = [g['coordinates']] if g['type'] == 'Polygon' else g['coordinates']
        for poly in polys:
            for ring in poly:
                rings.append(ring)
    pts, starts = [], []
    for ring in rings:
        starts.append(len(pts))
        for lon, lat in ring:
            pts.append((round(lat * 100), round(lon * 100)))
    starts.append(len(pts))
    with open(os.path.join(INC, 'map_data.h'), 'w', encoding='ascii') as o:
        o.write('// Generato da tools/gen_data.py da Natural Earth 1:110m land (dominio pubblico)\n#pragma once\n#include <stdint.h>\n')
        o.write(f'static const int MAP_NPTS = {len(pts)};\nstatic const int MAP_NSEG = {len(starts) - 1};\n')
        o.write('// lat, lon in centesimi di grado\nstatic const int16_t MAP_PTS[][2] = {\n')
        for i in range(0, len(pts), 8):
            o.write('  ' + ','.join(f'{{{a},{b}}}' for a, b in pts[i:i + 8]) + ',\n')
        o.write('};\nstatic const uint16_t MAP_SEG[] = {\n')
        for i in range(0, len(starts), 16):
            o.write('  ' + ','.join(str(s) for s in starts[i:i + 16]) + ',\n')
        o.write('};\n')
    return len(pts), len(starts) - 1


def cty(path):
    ents = []
    for line in open(path, encoding='latin-1'):
        if line[:1] in (' ', '\t') or ':' not in line:
            continue
        f = [x.strip() for x in line.split(':')]
        if len(f) < 8:
            continue
        name, lat, lon, pfx = f[0], float(f[4]), -float(f[5]), f[7]
        if pfx.startswith('*'):
            continue  # entita' valide solo per il WAE (non sono paesi DXCC)
        ents.append((pfx, ascii(name)[:28], round(lat * 100), round(lon * 100), 1 if pfx in LABELS else 0))
    missing = [p for p in LABELS if p not in {e[0] for e in ents}]
    with open(os.path.join(INC, 'dxcc_data.h'), 'w', encoding='ascii') as o:
        o.write('// Generato da tools/gen_data.py da cty.dat (country-files.com, AD1C)\n#pragma once\n#include <stdint.h>\n')
        o.write('struct Dxcc { const char *pfx; const char *name; int16_t lat; int16_t lon; uint8_t label; };\n')
        o.write(f'static const int DXCC_N = {len(ents)};\nstatic const Dxcc DXCC[] = {{\n')
        for p, n, a, b, l in ents:
            o.write(f'  {{"{p}","{n}",{a},{b},{l}}},\n')
        o.write('};\n')
    return len(ents), missing


if __name__ == '__main__':
    print('mappa (punti, segmenti):', land(sys.argv[1]))
    print('dxcc (paesi, etichette mancanti):', cty(sys.argv[2]))
