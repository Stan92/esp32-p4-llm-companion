# pc — Module 1 : comprendre un transformer en C#

Solution **`LlmLab.slnx`** (.NET 10, Visual Studio 2026).

| Projet | Rôle | État |
|---|---|---|
| `LlmLab.Inference` | `ModelConfig`, `MathOps`, `TransformerWeights`, `Transformer`, `XorShiftRandom`, `Sampler`, `TokenGenerator` ; moteur int8 du module 3 : `QuantizedOps`, `QuantizedTransformer`, `ModelLoader`, `ITransformer` | ✅ Fait |
| `LlmLab.Tokenizer` | `BpeTokenizer` (Load, Decode, Encode), `TokenStreamDecoder` | ✅ Fait |
| `LlmLab.Cli` | Programme de test : config du modèle, tokens suivants probables, génération de texte, **banc de mesure** | Fonctionne (étape 7) |
| `LlmLab.DatasetGenerator` | Module 2 : fabrique le jeu de données français du compagnon à partir de gabarits (`Templates\*.txt`). Module 4 : format agent avec appels d'outils (dossier `Agent\`, option `-f agent`). Contient aussi `MarkerFormatter` | ✅ Fait |
| `LlmLab.Evaluation` | Module 2 : banc d'évaluation, fait répondre un modèle à `test.txt` et juge chaque réponse. Module 4 : banc du mode agent avec faux outils (`-f agent`), contrôle du découpage en tokens (`-k`). Module 5 : contrôle carte / PC de l'agent (`-c journal.log`) | ✅ Fait |
| `LlmLab.Agent` | Module 4 : l'agent sur PC. `AgentRuntime` (boucle « appel d'outil → résultat »), `ModelSession` (reprendre une génération sans recalculer), `CallGrammar` (décodage contraint), `ITool` / `FakeTool` | ✅ Fait |
| `LlmLab.Tests` | Tests xUnit | Toutes les classes ci-dessus (445 tests) |

## 1. Télécharger le modèle (une fois)

Dans le navigateur, télécharge ces deux fichiers **dans `pc\models\`** :

- https://huggingface.co/karpathy/tinyllamas/resolve/main/stories260K/stories260K.bin
- https://huggingface.co/karpathy/tinyllamas/resolve/main/stories260K/tok512.bin

`stories260K` : ~260 000 paramètres, entraîné sur TinyStories (petites histoires en anglais), vocabulaire de 512 tokens.

## 2. Lancer

- Visual Studio : ouvrir `LlmLab.slnx`, projet de démarrage **LlmLab.Cli**, `F5`.
- Ou en ligne de commande, depuis `pc\` :
  ```
  dotnet run --project LlmLab.Cli
  dotnet run --project LlmLab.Cli -- -i "The little dog" -t 0.8 -s 42
  dotnet test
  ```

Options (toutes facultatives, mêmes valeurs par défaut que `run.c`) :

| Option | Rôle | Défaut |
|---|---|---|
| `-m` | Fichier modèle | `models\stories260K.bin` |
| `-i` | Texte de départ | `Once upon a time` |
| `-t` | Température (0 = toujours le token le plus probable) | 1.0 |
| `-p` | Top-p (1 = désactivé) | 0.9 |
| `-s` | Graine du hasard (0 = différente à chaque lancement) | 0 |
| `-n` | Nombre maximal de tokens (0 = tout le contexte) | 256 |
| `-x` | Version de `MatMul` : `scalar` (référence) ou `simd` (plus rapide) | `scalar` |
| `-b` | Banc de mesure sur ce nombre de répétitions, sans génération | — |

Pour mesurer la vitesse, toujours compiler en **Release** :
```
dotnet run -c Release --project LlmLab.Cli -- -b 7
```

## 3. La référence

`reference\llama2.c\` contient le dépôt d'Andrej Karpathy. Les fichiers à lire :

| Fichier | Contenu |
|---|---|
| `README.md` | Présentation, liste des modèles |
| `run.c` | **L'inférence complète en ~1000 lignes de C** : ta référence ligne à ligne |
| `model.py` | Le même modèle en PyTorch (utile au module 2) |

## 4. Les fichiers de référence

`tools\reference-logits\` contient deux programmes C qui incluent le vrai `run.c` et écrivent ses résultats pour « Once upon a time » dans `LlmLab.Tests\Reference\` :

| Programme | Fichier produit | Test C# |
|---|---|---|
| `logits_ref.c` | `stories260K_logits.csv` (5 × 512 logits) | `Forward_MatchesRunCLogits_ForOnceUponATime` |
| `generate_ref.c` | `stories260K_generation.csv` (tokens générés, 5 réglages) | `Generate_MatchesRunCTokens` |

Pour les régénérer (Visual Studio avec le C++ requis), depuis `tools\reference-logits\` :
```
.\build.bat
```

## Module 2 : entraînement

Le dossier `training\` contient les scripts d'entraînement (à lancer sur un Mac Apple Silicon ou dans WSL2, avec PyTorch et llama2.c) ; chacun décrit son usage en tête de fichier.

| Fichier | Rôle |
|---|---|
| `pretokenize.sh`, `pretokenize_limited.py` | Pré-tokenisation de TinyStories avec un nombre limité de processus |
| `speedtest.sh` | Durée d'une itération selon le lot, le type de nombres, la longueur de séquence |
| `profile_step.py` | Part du chargement des données et du calcul GPU dans une itération |
| `train_tinystories_small.sh` | Entraînement réduit d'un modèle de 260 K paramètres |
| `prepare_companion.sh`, `prepare_companion.py` | Corpus français : tokenizer BPE, export `.bin`, pré-tokenisation ; second argument `final` pour le modèle définitif (train + val + test) |
| `train_companion.sh`, `train_companion.py` | Entraînement sur le corpus français (lance `train.py` de llama2.c sans le modifier) |
| `export_q8.py` | Export d'un modèle entraîné au format int8, avec une taille de groupe valide |

Fabriquer le jeu de données français (sortie dans `training\data\companion\`, options `-n` lignes, `-s` graine, `-o` dossier, `-t` gabarits) :

```
dotnet run --project LlmLab.DatasetGenerator -- -n 100000 -s 42
dotnet run --project LlmLab.DatasetGenerator -- -n 120000 -s 42 -f agent -o training/data/companion-v3-agent    (corpus de l'agent)
```

Tester un modèle entraîné (son `tok512.bin` doit être dans le même dossier) :

```
dotnet run -c Release --project LlmLab.Cli -- -m models/tiny260k/tiny260k.bin -i "Once upon a time"
dotnet run -c Release --project LlmLab.Cli -- -m models/companion-v3-final/companion-v3-final.bin -i "<intent=sortie;meteo=pluie;temp_ext=9>" -t 0 -n 80
```

Évaluer un modèle sur le jeu de test (options : `-t` température, `-p` top-p, `-r` réponses par entrée, `-d` autre fichier, `-e` erreurs affichées, `-x simd`) :

```
dotnet run -c Release --project LlmLab.Evaluation -- -f agent -d training/data/companion-v3-agent/test.txt -m models/companion-v3-agent-mask/companion-v3-agent-mask.bin -x simd
```

L'option `-z` donne un tokenizer placé ailleurs ou nommé autrement que `tok512.bin`.

## Les étapes du module 1

1. ✅ Lire l'en-tête du modèle (`ModelConfig`) — fourni
2. ✅ `ModelConfig.ExpectedWeightCount()` — vérifier que tu as compris la structure du fichier
3. ✅ `BpeTokenizer` — `Load`, `Decode`, `Encode` (+ tests)
4. ✅ `MathOps` — `RmsNorm`, `Softmax`, `MatMul`, `Silu`, `SwiGlu`, `Rope` (+ tests)
5. ✅ `Transformer.Load` + `Forward` — logits identiques à `run.c`
6. ✅ Génération : échantillonnage (argmax, température, top-p) — tokens identiques à `run.c`
7. ✅ Mesurer les tokens/s, essayer le SIMD (`Vector<float>`) — × 1,7 sur le contexte entier, × 3,3 sur un contexte court
