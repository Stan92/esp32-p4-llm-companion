#!/usr/bin/env bash
# Prépare le corpus du compagnon (tokenizer + pré-tokenisation). Voir prepare_companion.py.
#
# Usage : bash <dossier training>/prepare_companion.sh [vocab] [final]
#   final : prépare l'entraînement du modèle définitif sur train + val + test (voir prepare_companion.py).
#   WSL : bash /mnt/e/esp-32-projects/llm/pc/training/prepare_companion.sh 512
#   Mac : bash ~/esp-32-projects/llm/pc/training/prepare_companion.sh 512
set -euo pipefail

# Dossier de ce script, quel que soit l'endroit d'où on le lance.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cd ~/llm/llama2.c
source .venv/bin/activate
PYTHONPATH=. python "${SCRIPT_DIR}/prepare_companion.py" "${1:-512}" "${2:-}"
