#!/usr/bin/env bash
# Entraîne un modèle sur le corpus français du compagnon (étape 4 du module 2).
# Le même script sert sous WSL (carte NVIDIA) et sur le Mac (GPU Apple) : le périphérique
# est choisi automatiquement par train_companion.py.
#
# Usage :
#   bash <dossier training>/train_companion.sh <nom> <vocab> <dim> <couches> <têtes> <têtes_kv> <itérations> [lot] [séquence] [multiple]
#   multiple (défaut 4) : hidden_dim est arrondi au multiple supérieur de cette valeur. Pour un modèle
#   destiné à la quantification int8, prendre 32 ou 64 : hidden_dim doit être un multiple de la
#   taille de groupe (voir export_q8.py).
# Exemples (modèle de 1,25 M de paramètres) :
#   WSL : bash /mnt/e/esp-32-projects/llm/pc/training/train_companion.sh mon-modele 512 128 6 8 8 5000
#   Mac : bash ~/esp-32-projects/llm/pc/training/train_companion.sh mon-modele 512 128 6 8 8 5000
#
# Avant : préparer les données avec prepare_companion.sh (même taille de vocabulaire).
# Suivre l'avancement : tail -f ~/llm/runs/<nom>/train.log
# Résultat            : ~/llm/runs/<nom>/model.bin
#
# Modèle définitif (entraîné sur toutes les données) : préparer avec « prepare_companion.sh 512 final »,
# puis mettre COMPANION_DATA_DIR=~/llm/data/companion-final devant la commande.
#
# Par défaut l'entraînement part en tâche de fond et le script rend la main.
# FOREGROUND=1 devant la commande : le script attend la fin de l'entraînement. À utiliser
# quand on pilote la machine à distance (ssh, wsl.exe) : WSL arrête les tâches de fond
# quand sa dernière session se ferme.
#
# Réglages fixes : float32, compile=False, lr 1e-3 (mesurés sur la GTX 1650 à l'étape 2 ;
# float32 et compile=False sont aussi les bons choix pour le GPU Apple).
# Séquences de 128 tokens : une ligne du corpus en fait une quarantaine, une fenêtre
# en contient donc plusieurs, et l'attention coûte 4 fois moins qu'à 256.
set -euo pipefail

NAME="$1"; VOCAB="$2"; DIM="$3"; LAYERS="$4"; HEADS="$5"; KV_HEADS="$6"; MAX_ITERS="$7"
BATCH="${8:-64}"
SEQ="${9:-128}"
MULTIPLE="${10:-4}"
OUT_DIR=~/llm/runs/"${NAME}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mkdir -p "${OUT_DIR}"
cd ~/llm/llama2.c
source .venv/bin/activate

# La commande est rangée dans un tableau : chaque argument reste intact, même avec des espaces.
# always_save_checkpoint=True : on garde le modèle de la DERNIÈRE évaluation, même si la
# perte de validation a légèrement remonté (sinon train.py ne garde que le meilleur).
# -u : Python écrit chaque ligne tout de suite dans le journal.
COMMAND=(python -u "${SCRIPT_DIR}/train_companion.py"
    --out_dir="${OUT_DIR}"
    --vocab_source=custom --vocab_size="${VOCAB}"
    --dim="${DIM}" --n_layers="${LAYERS}" --n_heads="${HEADS}" --n_kv_heads="${KV_HEADS}" --multiple_of="${MULTIPLE}"
    --max_seq_len="${SEQ}" --batch_size="${BATCH}" --gradient_accumulation_steps=1
    --learning_rate=1e-3 --dropout=0.05 --weight_decay=0.01 --beta2=0.99
    --warmup_iters=200 --max_iters="${MAX_ITERS}"
    --eval_interval=250 --eval_iters=20 --always_save_checkpoint=True
    --compile=False --dtype=float32)

# Sur le Mac, caffeinate -i empêche la mise en veille tant que l'entraînement tourne.
if command -v caffeinate > /dev/null; then
    COMMAND=(caffeinate -i "${COMMAND[@]}")
fi

export PYTHONPATH=.

if [ "${FOREGROUND:-0}" = "1" ]; then
    "${COMMAND[@]}" > "${OUT_DIR}/train.log" 2>&1
    echo "Entraînement ${NAME} terminé. Modèle : ${OUT_DIR}/model.bin"
else
    # setsid (Linux) détache complètement le processus du terminal ; il n'existe pas sur macOS,
    # où nohup suffit.
    if command -v setsid > /dev/null; then
        COMMAND=(setsid "${COMMAND[@]}")
    fi
    nohup "${COMMAND[@]}" > "${OUT_DIR}/train.log" 2>&1 < /dev/null &
    echo "Entraînement ${NAME} lancé pour ${MAX_ITERS} itérations. Journal : ${OUT_DIR}/train.log"
fi
