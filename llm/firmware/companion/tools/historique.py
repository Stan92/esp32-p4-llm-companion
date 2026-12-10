"""
Lit le journal des mesures du capteur gardé dans la flash de la carte (partition
« history ») et l'écrit dans un fichier CSV : une ligne par mesure, de la plus ancienne
à la plus récente. Le fichier s'ouvre dans un tableur.

Usage :  python tools\\historique.py COM6 mesures.csv
         python tools\\historique.py history.bin mesures.csv     (image déjà lue)

Avec un port série, la partition est d'abord lue par esptool (une dizaine de secondes),
ce qui REDÉMARRE la carte. Avec un fichier .bin, rien n'est demandé à la carte.

Le format lu ici est celui qu'écrit la carte (components/sensors/HistoryStore) : toute
modification se fait des deux côtés.

  La partition est une suite de secteurs de 4 096 octets. Chaque secteur :
    - un en-tête de 8 octets : la signature « HIS2 », puis un numéro d'ordre (le
      secteur au plus grand numéro est le plus récent) ;
    - 292 cases de 14 octets, une mesure par case :
        date (secondes depuis 1970, UTC ; 0 = inconnue), température en dixièmes de
        degré, humidité en pour cent, gaz en centaines d'ohms, pression en dixièmes
        d'hectopascal, somme de contrôle.
  Une case jamais écrite ne contient que des octets 0xFF.
"""
import csv
import os
import struct
import subprocess
import sys
import tempfile
from datetime import datetime

# L'emplacement de la partition « history » : les mêmes valeurs que dans partitions.csv.
PARTITION_OFFSET = 0xE20000
PARTITION_SIZE = 0x40000

SECTOR_SIZE = 4096
HEADER_SIZE = 8
RECORD_SIZE = 14
RECORDS_PER_SECTOR = (SECTOR_SIZE - HEADER_SIZE) // RECORD_SIZE
MAGIC = b"HIS2"


def checksum(record: bytes) -> int:
    """La somme de contrôle d'une mesure : la même que HistoryStore.cpp."""
    total = 0x5A5A
    for rank, byte in enumerate(record[:RECORD_SIZE - 2], start=1):
        total += byte * rank
    return total & 0xFFFF


def read_partition(port: str) -> bytes:
    """Lit la partition par esptool et rend ses octets."""
    with tempfile.TemporaryDirectory() as folder:
        image = os.path.join(folder, "history.bin")
        subprocess.run(
            [sys.executable, "-m", "esptool", "--chip", "esp32p4", "-p", port, "-b", "460800",
             "read-flash", hex(PARTITION_OFFSET), hex(PARTITION_SIZE), image],
            check=True)
        with open(image, "rb") as f:
            return f.read()


def decode(image: bytes):
    """Rend les mesures dans l'ordre du temps, et le nombre de cases abîmées."""
    # 1. Les secteurs qui portent la signature, triés par numéro d'ordre.
    sectors = []
    for start in range(0, len(image) - SECTOR_SIZE + 1, SECTOR_SIZE):
        if image[start:start + 4] == MAGIC:
            sequence = struct.unpack_from("<I", image, start + 4)[0]
            sectors.append((sequence, start))
    sectors.sort()

    # 2. Dans chaque secteur, les cases dans l'ordre.
    samples = []
    damaged = 0
    for _, start in sectors:
        for slot in range(RECORDS_PER_SECTOR):
            position = start + HEADER_SIZE + slot * RECORD_SIZE
            record = image[position:position + RECORD_SIZE]
            if record == b"\xFF" * RECORD_SIZE:
                continue   # case jamais écrite
            # "<IhhhHH" : petit-boutiste, un entier de 32 bits sans signe, trois de 16 bits
            # avec signe, deux de 16 bits sans signe.
            epoch, temperature, humidity, gas, pressure, check = struct.unpack("<IhhhHH", record)
            if check != checksum(record):
                damaged += 1   # écriture interrompue par une coupure de courant
                continue
            samples.append((epoch, temperature, humidity, gas, pressure))
    return samples, damaged


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 1

    source, out = sys.argv[1], sys.argv[2]
    if os.path.isfile(source):
        with open(source, "rb") as f:
            image = f.read()
    else:
        image = read_partition(source)

    samples, damaged = decode(image)

    # utf-8-sig : avec la marque d'en-tête qu'Excel attend pour lire les accents.
    with open(out, "w", newline="", encoding="utf-8-sig") as f:
        writer = csv.writer(f, delimiter=";")
        writer.writerow(["date (heure du PC)", "secondes depuis 1970", "température (°C)",
                         "humidité (%)", "gaz (kilo-ohms)", "pression (hPa)"])
        for epoch, temperature, humidity, gas, pressure in samples:
            # fromtimestamp convertit l'heure universelle en heure locale du PC.
            date = datetime.fromtimestamp(epoch).strftime("%Y-%m-%d %H:%M:%S") if epoch else ""
            writer.writerow([
                date,
                epoch if epoch else "",
                f"{temperature / 10:.1f}".replace(".", ","),
                humidity,
                f"{gas / 10:.1f}".replace(".", ",") if gas > 0 else "",
                f"{pressure / 10:.1f}".replace(".", ",") if pressure > 0 else "",
            ])

    print(f"{len(samples)} mesure(s) ecrite(s) dans {out}"
          + (f", {damaged} case(s) abimee(s) ignoree(s)" if damaged else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
