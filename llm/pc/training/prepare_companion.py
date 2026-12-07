"""
Prépare le corpus français du compagnon pour l'entraînement (étape 4 du module 2).

Trois opérations, les mêmes que pour TinyStories à l'étape 2, sur NOS fichiers :
    1. entraîner un tokenizer BPE (sentencepiece) sur train.txt ;
    2. l'exporter au format .bin lu par run.c et par LlmLab (BpeTokenizer.Load) ;
    3. pré-tokeniser train.txt et val.txt : chaque ligne devient BOS + ses tokens,
       le tout écrit bout à bout dans un fichier d'entiers 16 bits.

Utilisation : bash prepare_companion.sh [vocab] [final]   (WSL ou Mac, voir ce script)

Mode « final » (second argument) : pour le modèle définitif, une fois l'architecture choisie
et évaluée. L'entraînement porte alors sur train.txt + val.txt + test.txt réunis, pour que le
modèle ait vu toutes les valeurs (notamment celles proches des seuils). Conséquences :
    - le tokenizer n'est PAS refait : on reprend celui du mode normal, pour que le fichier
      tok<vocab>.bin déjà flashé sur la carte reste valable ;
    - les données vont dans ~/llm/data/companion-final ;
    - la perte de validation affichée pendant l'entraînement ne veut plus rien dire
      (le modèle a vu ces lignes), et test.txt ne peut plus servir à l'évaluer.

Entrée  : data/companion/{train,val}.txt, à côté de ce script
          (produits par : dotnet run --project LlmLab.DatasetGenerator)
Sortie  : ~/llm/data/companion/tok<vocab>.model, tok<vocab>.bin, tok<vocab>/*.bin

test.txt n'est PAS utilisé ici : il est réservé au banc d'évaluation (étape 5).

Corpus du mode agent (module 4) : mettre COMPANION_NAME=companion-agent devant la commande.
    - les données sont lues dans data/companion-agent et écrites dans ~/llm/data/companion-agent ;
    - les balises <call> et <result> sont déclarées comme SYMBOLES RÉSERVÉS : chacune devient
      un seul token, que le découpage BPE ne peut ni couper ni former par hasard ;
    - un fichier tokcheck.tsv est écrit (une ligne = les numéros de tokens, une tabulation,
      le texte) : le C# s'en sert pour vérifier qu'il découpe les lignes exactement comme ici ;
    - un MASQUE est écrit dans tok<vocab>-mask/ : pour chaque token, 1 si c'est au modèle de
      l'écrire (appel d'outil, phrase, fin de ligne), 0 si c'est le code qui l'écrit (la demande,
      le résultat d'un outil). Il sert à la « perte masquée » (voir train_companion.py).
"""

import os
import sys

import numpy as np
import sentencepiece as spm

from tokenizer import Tokenizer  # tokenizer.py de llama2.c

vocab_size = int(sys.argv[1]) if len(sys.argv) > 1 else 512
final = len(sys.argv) > 2 and sys.argv[2] == "final"

# Le dossier des données est cherché à côté de ce script : le même fichier fonctionne ainsi
# sous WSL (/mnt/e/esp-32-projects/...) et sur le Mac (~/esp-32-projects/...).
# COMPANION_NAME : nom du corpus (« companion » pour le module 2, « companion-agent » pour le module 4).
name = os.environ.get("COMPANION_NAME", "companion")
agent = name.endswith("-agent")
SOURCE_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", name)
NORMAL_DIR = os.path.expanduser(f"~/llm/data/{name}")
OUT_DIR = os.path.expanduser(f"~/llm/data/{name}-final") if final else NORMAL_DIR
prefix = os.path.join(OUT_DIR, f"tok{vocab_size}")
os.makedirs(prefix, exist_ok=True)

if final:
    # Reprendre le tokenizer du mode normal, à l'identique.
    import shutil
    source_model = os.path.join(NORMAL_DIR, f"tok{vocab_size}.model")
    if not os.path.isfile(source_model):
        sys.exit(f"Tokenizer absent : {source_model}. Lancer d'abord prepare_companion.sh sans « final ».")
    shutil.copyfile(source_model, prefix + ".model")

# ---- 1. Entraîner le tokenizer ------------------------------------------------------
# Mêmes options que tinystories.py (train_vocab) : ce sont elles qui donnent un fichier
# compatible avec run.c et LlmLab.
#   byte_fallback : 256 tokens « octet » de secours, pour tout caractère inconnu ;
#   split_digits  : chaque chiffre est un token à part (9 et 19 partagent le « 9 ») ;
#   identity      : aucun nettoyage du texte, les accents restent tels quels.
if not final:
    spm.SentencePieceTrainer.train(
        input=os.path.join(SOURCE_DIR, "train.txt"),
        model_prefix=prefix,
        model_type="bpe",
        vocab_size=vocab_size,
        self_test_sample_size=0,
        input_format="text",
        character_coverage=1.0,
        num_threads=os.cpu_count(),
        split_digits=True,
        allow_whitespace_only_pieces=True,
        byte_fallback=True,
        unk_surface=r" \342\201\207 ",
        normalization_rule_name="identity",
        # Symboles réservés du mode agent (liste vide sinon).
        user_defined_symbols=["<call>", "<result>"] if agent else [],
        minloglevel=1,  # moins de bavardage
    )

# ---- 2. Exporter au format .bin ------------------------------------------------------
tokenizer = Tokenizer(prefix + ".model")
tokenizer.export()  # écrit tok<vocab>.bin à côté du .model

# ---- Qui écrit quoi ? (mode agent) -----------------------------------------------------
def written_by_model(text, ids):
    """Pour chaque token d'une ligne : 1 si le modèle doit l'écrire, 0 si le code l'écrit.

    On marque d'abord chaque CARACTÈRE de la ligne, puis on reporte la marque sur les tokens
    (chaque token couvre quelques caractères, tous écrits par le même auteur).
    """
    # 1. Les caractères. La demande : le code.
    request_end = text.index(">") + 1
    flags = [0] * request_end
    position = request_end
    # Chaque tour d'outil : « <call>appel<result> » est du modèle, « résultat> » est du code.
    while text.startswith("<call>", position):
        result_tag = text.index("<result>", position)
        result_start = result_tag + len("<result>")
        result_end = text.index(">", result_start) + 1
        flags += [1] * (result_start - position)
        flags += [0] * (result_end - result_start)
        position = result_end
    # L'espace et la phrase : le modèle.
    flags += [1] * (len(text) - position)

    # 2. Les tokens. BOS en tête vaut 1 : en tant que token À PRÉDIRE, c'est la fin de la
    #    ligne précédente, donc le signal d'arrêt que le modèle doit apprendre à écrire.
    marks = [1]
    offset = -1  # le premier token commence par l'espace factice, absente du texte
    for token in ids[1:]:
        length = len(tokenizer.sp_model.id_to_piece(token))
        covered = {flags[i] for i in range(max(offset, 0), offset + length)}
        # Un token à cheval sur deux auteurs fausserait tout : on s'arrête plutôt que de deviner.
        assert len(covered) <= 1, f"token à cheval sur deux auteurs dans : {text}"
        marks.append(covered.pop() if covered else 0)
        offset += length
    assert offset == len(text), f"longueurs incohérentes pour : {text}"
    return marks


mask_dir = prefix + "-mask"
if agent:
    os.makedirs(mask_dir, exist_ok=True)

# ---- 3. Pré-tokeniser -----------------------------------------------------------------
# train.py prend le PREMIER fichier (ordre alphabétique) comme validation et les autres
# comme entraînement : d'où les préfixes 00_ et 01_.
# Quels fichiers texte composent chaque part. En mode final, tout va à l'entraînement ;
# la part « val » reste nécessaire à train.py, mais n'est plus une vraie validation.
train_sources = ["train", "val", "test"] if final else ["train"]
for split, filename, sources in (("val", "00_val.bin", ["val"]), ("train", "01_train.bin", train_sources)):
    all_tokens = []
    all_marks = []
    lengths = []
    for source in sources:
        with open(os.path.join(SOURCE_DIR, source + ".txt"), encoding="utf-8") as f:
            for line in f:
                # BOS au début de chaque ligne, pas de EOS : le modèle apprend qu'après une
                # phrase vient un BOS. C'est ce BOS qui arrête la génération dans LlmLab.
                tokens = tokenizer.encode(line.strip(), bos=True, eos=False)
                all_tokens.extend(tokens)
                lengths.append(len(tokens))
                if agent:
                    all_marks.extend(written_by_model(line.strip(), tokens))

    assert max(all_tokens) < 65536
    np.array(all_tokens, dtype=np.uint16).tofile(os.path.join(prefix, filename))
    if agent:
        # Même nom de fichier, même nombre d'éléments : le masque se lit en parallèle des tokens.
        assert len(all_marks) == len(all_tokens)
        np.array(all_marks, dtype=np.uint8).tofile(os.path.join(mask_dir, filename))
        print(f"{split:5s} : {100 * sum(all_marks) / len(all_marks):.1f} % des tokens sont à écrire par le modèle")
    print(f"{split:5s} : {len(lengths):6d} lignes, {len(all_tokens):8d} tokens, "
          f"moyenne {np.mean(lengths):5.1f} tokens par ligne, maximum {max(lengths)}")

# ---- 4. Fichier de contrôle du découpage (mode agent) -------------------------------------
# Les 3 000 premières lignes de val.txt avec leurs tokens, tels que sentencepiece les découpe
# sur la ligne ENTIÈRE. Le C# découpe morceau par morceau (entre les balises) : les deux
# doivent donner exactement les mêmes numéros.
if agent:
    with open(os.path.join(SOURCE_DIR, "val.txt"), encoding="utf-8") as f, \
         open(os.path.join(OUT_DIR, "tokcheck.tsv"), "w", encoding="utf-8") as out:
        for index, line in enumerate(f):
            if index >= 3000:
                break
            text = line.strip()
            ids = tokenizer.encode(text, bos=True, eos=False)
            out.write(" ".join(str(i) for i in ids) + "\t" + text + "\n")
    print(f"Contrôle  : {os.path.join(OUT_DIR, 'tokcheck.tsv')}")

print(f"Tokenizer : {prefix}.bin")
