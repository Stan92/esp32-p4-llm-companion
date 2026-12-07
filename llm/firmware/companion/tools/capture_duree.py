"""
Redémarre la carte et enregistre ses logs pendant une durée fixe, SANS s'arrêter à la
ligne « FIN » : sert à observer ce que la carte fait ensuite (rafraîchissement de la
météo, minuteries, horloge).

Usage :  python tools\\capture_duree.py COM6 sortie.log 90
"""
import sys
import time

import serial   # bibliothèque pyserial, fournie avec l'environnement ESP-IDF

port, out, duration = sys.argv[1], sys.argv[2], float(sys.argv[3])

with serial.Serial(port, 115200, timeout=0.2) as ser, open(out, "wb") as f:
    # Redémarrage par les lignes de contrôle du port série, comme le fait esptool :
    # RTS agit sur la broche de remise à zéro de la carte.
    ser.dtr = False
    ser.rts = True
    time.sleep(0.2)
    ser.rts = False

    end = time.time() + duration
    while time.time() < end:
        f.write(ser.read(4096))

print("capture terminee")
