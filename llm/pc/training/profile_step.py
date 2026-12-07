"""
Où passe le temps d'une itération d'entraînement ? (étape 2 du module 2)

Ce script chronomètre séparément les deux moitiés d'une itération :
    1. le CHARGEMENT d'un lot de données (fait par le processeur, en Python) ;
    2. le CALCUL sur ce lot (forward + backward + mise à jour, fait par le GPU).

Utilisation (dans WSL, depuis ~/llm/llama2.c, environnement activé) :
    PYTHONPATH=. python /mnt/e/esp-32-projects/llm/pc/training/profile_step.py [lot] [séquence] [type]
"""

import sys
import time
from functools import partial

import torch

from model import ModelArgs, Transformer
from tinystories import Task

batch_size = int(sys.argv[1]) if len(sys.argv) > 1 else 64
max_seq_len = int(sys.argv[2]) if len(sys.argv) > 2 else 256
dtype = sys.argv[3] if len(sys.argv) > 3 else "float16"
STEPS = 40

device = "cuda"
torch.backends.cuda.matmul.allow_tf32 = True
torch.backends.cudnn.allow_tf32 = True

# ---- 1. Chargement des données seul ------------------------------------------------
iter_batches = partial(
    Task.iter_batches, batch_size=batch_size, max_seq_len=max_seq_len,
    vocab_size=512, vocab_source="custom", device=device, num_workers=0)
batches = iter_batches(split="train")
X, Y = next(batches)  # le premier lot ouvre les fichiers : on ne le compte pas

start = time.time()
for _ in range(STEPS):
    X, Y = next(batches)
torch.cuda.synchronize()
data_ms = (time.time() - start) / STEPS * 1000

# ---- 2. Calcul seul, toujours sur le même lot -------------------------------------
model = Transformer(ModelArgs(
    dim=64, n_layers=5, n_heads=8, n_kv_heads=4, vocab_size=512,
    multiple_of=4, max_seq_len=max_seq_len, dropout=0.05)).to(device)
optimizer = model.configure_optimizers(0.01, 1e-3, (0.9, 0.99), "cuda")
scaler = torch.cuda.amp.GradScaler(enabled=(dtype == "float16"))
ptdtype = {"float32": torch.float32, "float16": torch.float16}[dtype]
ctx = torch.amp.autocast(device_type="cuda", dtype=ptdtype)


def step() -> None:
    with ctx:
        model(X, Y)
        loss = model.last_loss
    scaler.scale(loss).backward()
    scaler.unscale_(optimizer)
    torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
    scaler.step(optimizer)
    scaler.update()
    optimizer.zero_grad(set_to_none=True)


for _ in range(5):  # tours de chauffe
    step()
# Le GPU travaille en différé : synchronize() attend qu'il ait vraiment fini,
# sinon on ne mesurerait que le temps de lui ENVOYER le travail.
torch.cuda.synchronize()

start = time.time()
for _ in range(STEPS):
    step()
torch.cuda.synchronize()
compute_ms = (time.time() - start) / STEPS * 1000

tokens = batch_size * max_seq_len
print(f"lot {batch_size} x séquence {max_seq_len} ({tokens} tokens), {dtype}")
print(f"  chargement des données : {data_ms:7.1f} ms par lot")
print(f"  calcul sur le GPU      : {compute_ms:7.1f} ms par lot")
print(f"  mémoire GPU maximale   : {torch.cuda.max_memory_allocated() / 2**20:7.0f} Mo")
print(f"  débit si calcul seul   : {tokens / compute_ms * 1000:9.0f} tokens/s")
