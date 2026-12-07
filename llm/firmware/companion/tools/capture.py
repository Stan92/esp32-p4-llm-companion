"""
Redémarre la carte et enregistre ses logs dans un fichier, jusqu'à la ligne « FIN »
écrite par main.cpp (ou jusqu'au délai).

Sert à récupérer les réponses du modèle sans ouvrir de moniteur interactif, pour les
comparer à celles du moteur C#.

Utilisation (terminal ESP-IDF, dont le Python contient pyserial) :
    python tools\\capture.py COM6 sortie.log 300
"""
import sys
import time

import serial

port, out, timeout = sys.argv[1], sys.argv[2], float(sys.argv[3])

ser = serial.Serial(port, 115200, timeout=0.2)

# Impulsion sur la broche RESET de la carte (reliée au signal RTS du convertisseur USB).
ser.dtr = False
ser.rts = True
time.sleep(0.2)
ser.rts = False

deadline = time.time() + timeout
received = b""
with open(out, "wb") as f:
    while time.time() < deadline:
        data = ser.read(4096)
        if not data:
            continue
        f.write(data)
        f.flush()
        received += data
        if b"\nFIN" in received:
            time.sleep(0.5)
            f.write(ser.read(4096))   # les dernières lignes après FIN
            break

ser.close()
