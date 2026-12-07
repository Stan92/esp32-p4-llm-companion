#!/usr/bin/env bash
# Lance la pré-tokenisation de TinyStories en tâche de fond, détachée du terminal.
#
# Usage (dans WSL) : bash /mnt/e/esp-32-projects/llm/pc/training/pretokenize.sh [vocab] [processus]
#   vocab     : taille du vocabulaire (défaut 512)
#   processus : nombre de processus en parallèle (défaut 6, environ 1,5 Go chacun)
#
# Suivre l'avancement : ls ~/llm/llama2.c/data/tok512 | wc -l     (50 fichiers à la fin)
# Journal             : /tmp/pretok.log
#
# nohup + setsid : le travail continue même si le terminal qui l'a lancé se ferme.
set -euo pipefail

VOCAB="${1:-512}"
WORKERS="${2:-6}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cd ~/llm/llama2.c
source .venv/bin/activate

# Repartir d'un dossier propre : un fichier .bin à moitié écrit fausserait l'entraînement.
rm -f "data/tok${VOCAB}"/*.bin

PYTHONPATH=. nohup setsid python "${SCRIPT_DIR}/pretokenize_limited.py" "${VOCAB}" "${WORKERS}" \
    > /tmp/pretok.log 2>&1 < /dev/null &

echo "Pré-tokenisation lancée (vocabulaire ${VOCAB}, ${WORKERS} processus)."
