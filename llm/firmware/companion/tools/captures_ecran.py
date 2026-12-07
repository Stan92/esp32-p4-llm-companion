"""
Récupère les copies d'écran envoyées par la carte et en fait des images PNG.

Le firmware doit être compilé avec kEssaiCaptures = true (main.cpp) : la carte fait alors
défiler ses écrans et écrit chacun dans ses logs, sous cette forme :

    ECRAN_DEBUT|nom|largeur|hauteur
    ECRAN|nom|numéro|<octets en hexadécimal>   (autant de lignes qu'il faut, numérotées depuis 0)
    ECRAN_FIN|nom|<nombre d'octets envoyés>
    ...
    CAPTURES_FIN

Les octets sont l'image compressée en « plages » : trois octets par plage, la longueur
moins un, puis les deux octets d'un pixel RGB565 (5 bits de rouge, 6 de vert, 5 de bleu).

Usage :  python tools\\captures_ecran.py COM6 dossier_de_sortie 900
         (port série, dossier des images, durée maximale d'attente en secondes)
"""
import os
import struct
import sys
import time
import zlib

import serial   # bibliothèque pyserial, fournie avec l'environnement ESP-IDF

port, out_dir, timeout = sys.argv[1], sys.argv[2], float(sys.argv[3])
os.makedirs(out_dir, exist_ok=True)


def write_png(path, width, height, rgb):
    """Écrit une image PNG sans bibliothèque : un en-tête, les pixels compressés, une fin."""
    def chunk(kind, data):
        # Un bloc PNG : longueur, type, données, somme de contrôle du type et des données.
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    # Chaque ligne de pixels est précédée d'un octet « filtre » (0 = aucun).
    rows = b"".join(b"\x00" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))   # 8 bits, RGB
        f.write(chunk(b"IDAT", zlib.compress(rows, 9)))
        f.write(chunk(b"IEND", b""))


def decode(packed, width, height):
    """Plages RGB565 → octets RGB (3 par pixel). Rend None si le compte n'y est pas."""
    rgb = bytearray()
    for i in range(0, len(packed) - 2, 3):
        count = packed[i] + 1
        pixel = packed[i + 1] | (packed[i + 2] << 8)
        r, g, b = (pixel >> 11) & 0x1F, (pixel >> 5) & 0x3F, pixel & 0x1F
        # Passage de 5 ou 6 bits à 8 bits : on recopie les bits de poids fort en bas,
        # pour que le blanc (31) donne bien 255 et non 248.
        rgb += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))) * count
    return bytes(rgb) if len(rgb) == width * height * 3 else None


screens = {}    # nom → {"size": (largeur, hauteur), "data": bytearray}
saved, failed = [], []

with serial.Serial(port, 115200, timeout=0.5) as ser:
    # Un grand tampon de réception : une image arrive d'un seul trait, plus vite que
    # ce script ne lit quand il écrit un fichier.
    ser.set_buffer_size(rx_size=1 << 20)

    # Redémarrage par les lignes de contrôle du port série, comme le fait esptool :
    # RTS agit sur la broche de remise à zéro de la carte.
    ser.dtr = False
    ser.rts = True
    time.sleep(0.2)
    ser.rts = False

    end = time.time() + timeout
    done = False
    while time.time() < end and not done:
        line = ser.readline().decode("utf-8", errors="replace").strip()
        if line.startswith("ECRAN_DEBUT|"):
            _, name, width, height = line.split("|")
            screens[name] = {"size": (int(width), int(height)), "data": bytearray(), "next": 0, "lost": 0}
        elif line.startswith("ECRAN|"):
            try:
                _, name, index, text = line.split("|", 3)
                screen = screens[name]
                data = bytes.fromhex(text)
                screen["lost"] += int(index) - screen["next"]    # lignes sautées avant celle-ci
                screen["next"] = int(index) + 1
                screen["data"] += data
            except (KeyError, ValueError):
                pass    # ligne abîmée : le contrôle du nombre d'octets le révélera
        elif line.startswith("ECRAN_FIN|"):
            _, name, total = line.split("|")
            screen = screens.get(name)
            rgb = None
            if screen is not None and len(screen["data"]) == int(total):
                rgb = decode(screen["data"], *screen["size"])
            if rgb is None:
                failed.append(name)
                got = len(screen["data"]) if screen else 0
                lost = screen["lost"] if screen else 0
                print(f"{name} : image incomplete, ignoree ({got} octets sur {total}, {lost} ligne(s) sautee(s))")
            else:
                path = os.path.join(out_dir, name + ".png")
                write_png(path, *screen["size"], rgb)
                saved.append(name)
                print(f"{name} : {path} ({int(total)} octets recus)")
        elif line.startswith("CAPTURES_FIN"):
            done = True
        elif line.startswith(("TUILE|", "COURBES|", "VEILLE|", "PREVISIONS|")) or "Guru" in line:
            print(line[:150])

print(f"{len(saved)} image(s) ecrite(s), {len(failed)} en echec" + ("" if done else " ; ARRET SUR DELAI"))
sys.exit(0 if done and not failed else 1)
