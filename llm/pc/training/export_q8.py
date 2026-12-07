"""
Exporte un modèle entraîné au format int8 (« version 2 » de llama2.c, lu par runq.c),
étape 5 du module 3.

Quantifier = remplacer chaque poids float (4 octets) par un entier de -127 à 127 (1 octet).
Les poids sont découpés en GROUPES ; chaque groupe garde un facteur d'échelle (un float) :
    poids ≈ entier × échelle du groupe

Pourquoi ce script plutôt que « python export.py --version 2 » :
le moteur runq.c suppose que la taille d'entrée de chaque multiplication de matrice
(dim, et hidden_dim pour w2) est un multiple de la taille de groupe. export.py ne le
vérifie que pour dim. Avec hidden_dim = 344 et des groupes de 64, l'export réussit mais
runq.c calcule faux, sans message. Ce script choisit la plus grande taille de groupe
(64 au plus) qui divise à la fois dim et hidden_dim, et refuse de continuer sinon.

Utilisation (depuis ~/llm/llama2.c, environnement activé) :
    PYTHONPATH=. python <dossier training>/export_q8.py <nom>
Entrée  : ~/llm/runs/<nom>/ckpt.pt
Sortie  : ~/llm/runs/<nom>/model_q8.bin
"""

import os
import sys

from export import load_checkpoint, version2_export  # export.py de llama2.c

name = sys.argv[1]
run_dir = os.path.expanduser(f"~/llm/runs/{name}")

model = load_checkpoint(os.path.join(run_dir, "ckpt.pt"))
dim = model.params.dim
hidden_dim = model.layers[0].feed_forward.w1.weight.shape[0]

# Plus grande puissance de 2 (64 au plus) qui divise dim ET hidden_dim.
group_size = 64
while group_size > 1 and (dim % group_size != 0 or hidden_dim % group_size != 0):
    group_size //= 2
if group_size < 4:
    sys.exit(f"dim={dim} et hidden_dim={hidden_dim} n'ont pas de diviseur commun utilisable : "
             "réentraîner avec --multiple_of=32 ou 64.")

print(f"dim {dim}, hidden_dim {hidden_dim} -> groupes de {group_size}")
out_path = os.path.join(run_dir, "model_q8.bin")
version2_export(model, out_path, group_size=group_size)
print(f"Écrit : {out_path} ({os.path.getsize(out_path)} octets)")
