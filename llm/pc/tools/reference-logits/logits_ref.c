/* =====================================================================================
 * logits_ref.c : écrit les logits de RÉFÉRENCE calculés par run.c (llama2.c).
 * =====================================================================================
 * But : prouver que Transformer.Forward (C#) calcule exactement comme run.c.
 * Ce programme donne une suite de tokens au VRAI code de référence et écrit tous les
 * logits obtenus dans un fichier CSV. Le test C# TransformerTests relit ce fichier et
 * compare, à 1e-4 près.
 *
 * Astuce : on n'a pas modifié run.c. On l'INCLUT tel quel (#include copie le texte du
 * fichier ici, comme si on l'avait collé). La constante TESTING désactive son main(),
 * ce qui nous laisse écrire le nôtre.
 *
 * Compilation et exécution : voir build.bat dans ce dossier.
 * Usage : logits_ref <modele.bin> <sortie.csv>
 * ===================================================================================== */

#define TESTING
#include "run.c"

int main(int argc, char* argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: logits_ref <modele.bin> <sortie.csv>\n");
        return 1;
    }

    /* "Once upon a time" encodé par tok512.bin, avec le token de début (BOS = 1) :
       BOS, " Once", " upon", " a", " time".
       Mêmes ids que le test C# BpeTokenizerTests.Encode_OnceUponATime. */
    int tokens[] = { 1, 403, 407, 261, 378 };
    int token_count = sizeof(tokens) / sizeof(tokens[0]);

    Transformer transformer;
    build_transformer(&transformer, argv[1]);

    FILE* out = fopen(argv[2], "w");
    if (!out) { fprintf(stderr, "Impossible de creer %s\n", argv[2]); return 1; }

    /* Une ligne par position : position;token;logit0;logit1;...;logit511
       %.9g = 9 chiffres significatifs : assez pour retrouver un float 32 bits exactement. */
    for (int pos = 0; pos < token_count; pos++) {
        float* logits = forward(&transformer, tokens[pos], pos);
        fprintf(out, "%d;%d", pos, tokens[pos]);
        for (int i = 0; i < transformer.config.vocab_size; i++) {
            fprintf(out, ";%.9g", logits[i]);
        }
        fprintf(out, "\n");
    }

    fclose(out);
    free_transformer(&transformer);
    printf("%d positions ecrites dans %s\n", token_count, argv[2]);
    return 0;
}
