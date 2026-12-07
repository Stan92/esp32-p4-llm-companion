#!/usr/bin/env bash
# Mesure la vitesse d'entraînement pour plusieurs réglages (étape 2 du module 2).
#
# Usage (dans WSL) : bash /mnt/e/esp-32-projects/llm/pc/training/speedtest.sh "32 float32" "64 float32"
#   Chaque argument = "taille_du_lot type_de_nombres [compile] [longueur_de_séquence]".
#   Défauts : compile=False, longueur 512.
#
# Pour chaque réglage : entraîne pendant 60 secondes, puis affiche la durée d'une
# itération (dernières lignes) et la mémoire GPU occupée.
set -uo pipefail

cd ~/llm/llama2.c
source .venv/bin/activate

for config in "$@"; do
    read -r batch dtype compile seqlen <<< "${config}"
    compile="${compile:-False}"
    seqlen="${seqlen:-512}"
    echo "=== lot ${batch}, ${dtype}, compile=${compile}, séquence ${seqlen} ==="

    # Modèle de la taille de stories260K. eval_interval très grand : pas d'évaluation
    # pendant la mesure (sauf celle du départ, réduite à 2 lots).
    timeout 90 python -u train.py \
        --out_dir=/tmp/speedtest --vocab_source=custom --vocab_size=512 \
        --dim=64 --n_layers=5 --n_heads=8 --n_kv_heads=4 --multiple_of=4 \
        --max_seq_len="${seqlen}" --batch_size="${batch}" --gradient_accumulation_steps=1 \
        --learning_rate=1e-3 --dropout=0.05 --weight_decay=0.01 --beta2=0.99 \
        --warmup_iters=1000 --max_iters=100000 \
        --eval_interval=100000 --eval_iters=2 \
        --compile="${compile}" --dtype="${dtype}" > /tmp/speedtest.log 2>&1 &

    sleep 80
    echo "GPU (utilisation, mémoire) : $(nvidia-smi --query-gpu=utilization.gpu,memory.used --format=csv,noheader)"
    wait
    grep -E "^[0-9]+ \| " /tmp/speedtest.log | tail -2
    grep -E "Error|error" /tmp/speedtest.log | tail -2
done
