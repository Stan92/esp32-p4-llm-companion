"""
Pré-tokenisation de TinyStories avec un nombre LIMITÉ de processus.

Pourquoi ce script ?
    `python tinystories.py pretokenize` lance un processus par cœur du processeur
    (16 sur ce PC). Chaque processus charge un fichier JSON d'environ 130 Mo, qui
    occupe plus de 1 Go une fois en mémoire. 16 processus dépassent les 15 Go alloués
    à WSL : Linux en tue plusieurs (« OOM kill », Out Of Memory), et le script de
    llama2.c affiche quand même « Done. » sans signaler l'erreur.

    Ce script appelle LA MÊME fonction de llama2.c (process_shard), mais avec
    4 processus seulement, et il vérifie le résultat de chacun.

Utilisation (dans WSL, environnement Python activé, depuis ~/llm/llama2.c) :
    PYTHONPATH=. python /mnt/e/esp-32-projects/llm/pc/training/pretokenize_limited.py 512

Comparaison C# : ProcessPoolExecutor ressemble à Parallel.ForEach avec
MaxDegreeOfParallelism, sauf que ce sont des PROCESSUS séparés et non des threads
(en Python, un seul thread à la fois peut exécuter du code Python).
"""

import glob
import os
import sys
from concurrent.futures import ProcessPoolExecutor
from functools import partial

# Fonctions et constantes du dépôt llama2.c (d'où le PYTHONPATH=. ci-dessus).
from tinystories import DATA_CACHE_DIR, process_shard

DEFAULT_WORKERS = 4  # 4 processus x ~1,5 Go : tient largement dans 15 Go


def main() -> None:
    # Arguments : taille du vocabulaire, puis (facultatif) nombre de processus.
    vocab_size = int(sys.argv[1]) if len(sys.argv) > 1 else 512
    max_workers = int(sys.argv[2]) if len(sys.argv) > 2 else DEFAULT_WORKERS

    data_dir = os.path.join(DATA_CACHE_DIR, "TinyStories_all_data")
    shards = sorted(glob.glob(os.path.join(data_dir, "*.json")))
    assert shards, f"Aucun fichier .json dans {data_dir}"

    # Dossier de sortie : data/tok512/data00.bin, data01.bin, ...
    bin_dir = os.path.join(DATA_CACHE_DIR, f"tok{vocab_size}")
    os.makedirs(bin_dir, exist_ok=True)

    work = partial(process_shard, vocab_size=vocab_size)
    with ProcessPoolExecutor(max_workers=max_workers) as executor:
        # list(...) force la lecture de tous les résultats : si un processus a
        # échoué, l'exception est relevée ICI au lieu de passer inaperçue.
        list(executor.map(work, enumerate(shards)))

    produced = glob.glob(os.path.join(bin_dir, "*.bin"))
    print(f"\n{len(produced)} fichiers .bin sur {len(shards)} attendus dans {bin_dir}")
    if len(produced) != len(shards):
        sys.exit(1)


if __name__ == "__main__":
    main()
