"""
Lance train.py de llama2.c sur le corpus du compagnon au lieu de TinyStories.

train.py va chercher ses données dans « data/tok<vocab>/ », le dossier de TinyStories.
Plutôt que de modifier llama2.c, on change ce dossier juste avant de lancer train.py :
tinystories.DATA_CACHE_DIR est une simple variable du module, lue au moment de charger
les données. Tous les arguments (--dim=64, etc.) sont passés tels quels à train.py.

Le script choisit aussi le périphérique de calcul si la ligne de commande ne le donne pas :
« cuda » (carte NVIDIA, sous WSL), sinon « mps » (GPU Apple, sur le Mac), sinon « cpu ».

Perte masquée (module 4) : COMPANION_MASK=1 devant la commande.
Dans une ligne du mode agent, une partie du texte est écrite par le CODE (la demande, les
résultats d'outils) et le reste par le MODÈLE (les appels, la phrase). Sans masque, le modèle
est noté sur tout : il dépense de l'effort à « deviner » des températures tirées au hasard,
ce qui est impossible et inutile. Avec le masque, la perte ne compte que les tokens que le
modèle devra réellement écrire. Techniquement, la cible des autres tokens est remplacée par
-1, valeur que la fonction de perte de llama2.c ignore (ignore_index=-1).
Attention : la perte affichée n'est alors plus comparable à celle d'un entraînement sans masque.

Utilisation : voir train_companion.sh.
"""

import os
import runpy
import sys

import torch

import tinystories

if not any(arg.startswith("--device=") for arg in sys.argv[1:]):
    if torch.cuda.is_available():
        device = "cuda"
    elif torch.backends.mps.is_available():
        device = "mps"
    else:
        device = "cpu"
    # train.py lit ses réglages dans sys.argv : on y ajoute le nôtre.
    sys.argv.append(f"--device={device}")
    print(f"Périphérique choisi automatiquement : {device}")

# COMPANION_DATA_DIR permet de désigner un autre dossier de données, par exemple
# ~/llm/data/companion-final pour l'entraînement du modèle définitif.
tinystories.DATA_CACHE_DIR = os.path.expanduser(os.environ.get("COMPANION_DATA_DIR", "~/llm/data/companion"))
print(f"Données : {tinystories.DATA_CACHE_DIR}")

# ---- Perte masquée ----------------------------------------------------------------------
if os.environ.get("COMPANION_MASK") == "1":
    import glob
    import random

    import numpy as np

    def masked_iter(self):
        """Remplace PretokDataset.__iter__ : mêmes fenêtres de tokens, cibles masquées en plus."""
        rng = random.Random(42)
        bin_dir = os.path.join(tinystories.DATA_CACHE_DIR, f"tok{self.vocab_size}")
        shards = sorted(glob.glob(os.path.join(bin_dir, "*.bin")))
        # Comme train.py : le premier fichier sert à la validation, les autres à l'entraînement.
        shards = shards[1:] if self.split == "train" else shards[:1]
        while True:
            rng.shuffle(shards)
            for shard in shards:
                tokens = np.memmap(shard, dtype=np.uint16, mode="r")
                # Le masque : même nom, dans le dossier voisin tok<vocab>-mask.
                marks = np.memmap(os.path.join(bin_dir + "-mask", os.path.basename(shard)), dtype=np.uint8, mode="r")
                assert len(marks) == len(tokens), "le masque et les tokens n'ont pas la même longueur"
                windows = list(range(len(tokens) // self.max_seq_len - 1))
                rng.shuffle(windows)
                for index in windows:
                    start = index * self.max_seq_len
                    end = start + self.max_seq_len + 1
                    chunk = torch.from_numpy(tokens[start:end].astype(np.int64))
                    keep = torch.from_numpy(marks[start:end].astype(np.int64))
                    x = chunk[:-1]
                    # La cible du token i est le token i+1 ; elle ne compte que si le token i+1
                    # est à écrire par le modèle. Sinon : -1, ignoré par la perte.
                    y = torch.where(keep[1:] == 1, chunk[1:], torch.full_like(chunk[1:], -1))
                    yield x, y

    tinystories.PretokDataset.__iter__ = masked_iter
    print("Perte masquée : seuls les tokens écrits par le modèle comptent")

# Exécute train.py comme si on avait tapé « python train.py ... ».
runpy.run_path("train.py", run_name="__main__")
