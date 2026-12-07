#!/usr/bin/env bash
# Entraînement RÉDUIT d'un modèle de la taille de stories260K sur TinyStories
# (étape 2 du module 2). But : comprendre le pipeline et voir la perte baisser,
# pas égaler le modèle de Karpathy.
#
# Usage (dans WSL) : bash /mnt/e/esp-32-projects/llm/pc/training/train_tinystories_small.sh [itérations]
#   itérations : nombre d'itérations (défaut 10000, soit environ 30 minutes sur une GTX 1650)
#
# Suivre l'avancement : tail -f ~/llm/runs/tiny260k/train.log
# Résultat            : ~/llm/runs/tiny260k/model.bin (format lisible par run.c et par LlmLab)
#
# Différences avec la recette officielle de stories260K (voir la page Hugging Face
# karpathy/tinyllamas, dossier stories260K), imposées par la GTX 1650 (4 Go) :
#
#   réglage           officiel   ici       pourquoi
#   max_seq_len       512        256       la mémoire et le temps de l'attention croissent
#                                          avec le CARRÉ de la longueur de séquence
#   batch_size        128        64        128 x 512 dépasse les 4 Go : le pilote déborde
#                                          sur la mémoire du PC et tout devient 20 fois plus lent
#   dtype             bfloat16   float32   bfloat16 non géré par cette carte ; float16 y est
#                                          plus lent que float32 (mesuré)
#   compile           True       False     gain mesuré faible (8 %), une source de soucis en moins
#   max_iters         100000     10000     version courte
#   warmup_iters      1000       500       proportionné à la durée
#   eval_interval     2000       500       plus de points sur la courbe de perte
set -euo pipefail

MAX_ITERS="${1:-10000}"
OUT_DIR=~/llm/runs/tiny260k

mkdir -p "${OUT_DIR}"
cd ~/llm/llama2.c
source .venv/bin/activate

# -u : Python écrit chaque ligne tout de suite dans le journal (pas de mise en tampon).
nohup setsid python -u train.py \
    --out_dir="${OUT_DIR}" \
    --vocab_source=custom --vocab_size=512 \
    --dim=64 --n_layers=5 --n_heads=8 --n_kv_heads=4 --multiple_of=4 \
    --max_seq_len=256 --batch_size=64 --gradient_accumulation_steps=1 \
    --learning_rate=1e-3 --dropout=0.05 --weight_decay=0.01 --beta2=0.99 \
    --warmup_iters=500 --max_iters="${MAX_ITERS}" \
    --eval_interval=500 --eval_iters=50 \
    --compile=False --dtype=float32 \
    > "${OUT_DIR}/train.log" 2>&1 < /dev/null &

echo "Entraînement lancé pour ${MAX_ITERS} itérations. Journal : ${OUT_DIR}/train.log"
