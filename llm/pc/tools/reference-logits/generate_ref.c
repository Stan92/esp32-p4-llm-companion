/* =====================================================================================
 * generate_ref.c : écrit les tokens GÉNÉRÉS par run.c (llama2.c), pour plusieurs réglages.
 * =====================================================================================
 * But : prouver que la génération C# (Sampler + TokenGenerator) choisit exactement les
 * mêmes tokens que run.c, y compris quand le hasard intervient. C'est possible parce que
 * le « hasard » d'un ordinateur est un calcul : avec la même graine (seed) et le même
 * algorithme (xorshift), on obtient la même suite de nombres.
 *
 * Comme logits_ref.c, ce programme INCLUT run.c sans le modifier. La boucle ci-dessous
 * est une copie de la fonction generate() de run.c, où l'affichage du texte est remplacé
 * par l'écriture des identifiants de tokens dans un fichier.
 *
 * Fichier produit (une ligne par cas) :
 *   rng;<graine>;<5 premiers nombres de random_u32>
 *   gen;<température>;<top-p>;<graine>;<pas>;<token>;<token>;...
 *
 * Compilation et exécution : voir build.bat dans ce dossier.
 * Usage : generate_ref <modele.bin> <sortie.csv>
 * ===================================================================================== */

#define TESTING
#include "run.c"

/* "Once upon a time" encodé par tok512.bin : BOS, " Once", " upon", " a", " time". */
static int prompt_tokens[] = { 1, 403, 407, 261, 378 };
static int num_prompt_tokens = 5;

static void run_case(FILE* out, Transformer* transformer,
                     float temperature, float topp, unsigned long long seed, int steps) {
    Sampler sampler;
    build_sampler(&sampler, transformer->config.vocab_size, temperature, topp, seed);

    fprintf(out, "gen;%g;%g;%llu;%d", temperature, topp, seed, steps);

    /* --- copie de la boucle de generate() dans run.c --- */
    int next;
    int token = prompt_tokens[0];
    int pos = 0;
    while (pos < steps) {
        float* logits = forward(transformer, token, pos);
        if (pos < num_prompt_tokens - 1) {
            next = prompt_tokens[pos + 1];      /* encore dans le texte de départ */
        } else {
            next = sample(&sampler, logits);    /* le modèle choisit */
        }
        pos++;
        if (next == 1) { break; }               /* BOS = fin de l'histoire */
        fprintf(out, ";%d", next);              /* (run.c affiche le texte ici) */
        token = next;
    }
    fprintf(out, "\n");
    free_sampler(&sampler);
}

int main(int argc, char* argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: generate_ref <modele.bin> <sortie.csv>\n");
        return 1;
    }

    Transformer transformer;
    build_transformer(&transformer, argv[1]);

    FILE* out = fopen(argv[2], "w");
    if (!out) { fprintf(stderr, "Impossible de creer %s\n", argv[2]); return 1; }

    /* Les 5 premiers nombres du générateur aléatoire pour la graine 42. */
    unsigned long long state = 42;
    fprintf(out, "rng;42");
    for (int i = 0; i < 5; i++) { fprintf(out, ";%u", random_u32(&state)); }
    fprintf(out, "\n");

    /*        température  top-p  graine  pas                                         */
    run_case(out, &transformer, 0.0f, 0.9f,   1, 100);  /* argmax : aucun hasard      */
    run_case(out, &transformer, 1.0f, 0.9f,  42, 100);  /* réglages par défaut de run.c */
    run_case(out, &transformer, 1.0f, 1.0f,  42, 100);  /* top-p désactivé            */
    run_case(out, &transformer, 0.8f, 0.9f, 123, 100);  /* température plus basse     */
    run_case(out, &transformer, 1.0f, 0.9f,   7, 512);  /* contexte entier            */

    fclose(out);
    free_transformer(&transformer);
    printf("Generation de reference ecrite dans %s\n", argv[2]);
    return 0;
}
