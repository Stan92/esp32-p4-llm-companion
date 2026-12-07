namespace LlmLab.DatasetGenerator.Agent;

/// <summary>Un exemple d'entraînement du mode agent : une demande, des tours d'outils, une phrase.</summary>
/// <param name="Canonical">
/// Le même exemple écrit à la façon du module 2, avec TOUS les champs dans l'entrée. Il n'est pas
/// écrit dans le fichier ; il sert à répartir les exemples entre entraînement, validation et test
/// (deux lignes qui portent les mêmes valeurs vont du même côté, qu'elles passent par un outil ou non)
/// et à juger les réponses.
/// </param>
/// <param name="Request">La demande : <c>&lt;intent=sortie&gt;</c>, ou <c>&lt;intent=pomodoro_start;min=25&gt;</c>.</param>
/// <param name="Turns">Les appels d'outils et leurs résultats, dans l'ordre ; vide si aucun outil n'est nécessaire.</param>
public sealed record AgentExample(Example Canonical, string Request, IReadOnlyList<ToolTurn> Turns)
{
    /// <summary>La ligne écrite dans le fichier d'entraînement.</summary>
    public string ToLine() => AgentFormat.FormatLine(Request, Turns, Canonical.Output);
}

/// <summary>
/// Fabrique les exemples du mode agent à partir des mêmes intentions et des mêmes phrases
/// que le module 2.
/// </summary>
/// <remarks>
/// Pour chaque exemple : on tire une situation comme au module 2 (toutes les valeurs sont alors
/// connues), puis on décide, outil par outil, si ses valeurs sont DONNÉES dans la demande ou si
/// le modèle doit aller les CHERCHER. C'est ce second tirage qui fait du choix d'outil une vraie
/// décision : la même intention mène tantôt à zéro appel, tantôt à un, tantôt à deux.
/// </remarks>
/// <param name="recipes">Recettes des intentions à couvrir ; chacune a la même chance d'être tirée.</param>
/// <param name="phrases">Gabarits de phrases.</param>
public sealed class AgentDatasetBuilder(IReadOnlyList<AgentRecipe> recipes, PhraseBook phrases)
{
    /// <summary>
    /// Chance, sur 100, qu'une information soit déjà dans la demande (donc sans appel d'outil).
    /// Ne concerne que les outils de lecture ; un outil d'action est toujours appelé.
    /// </summary>
    public const int AlreadyKnownPercent = 25;

    /// <summary>Fabrique un exemple.</summary>
    /// <exception cref="InvalidOperationException">La phrase obtenue enfreint une règle (chiffre, marqueur inconnu).</exception>
    public AgentExample Next(Random random)
    {
        AgentRecipe recipe = recipes[random.Next(recipes.Count)];
        Scenario scenario = recipe.Intent.Draw(random);

        // Tous les champs connus : ceux de la situation, plus ceux que les outils rendent en plus.
        List<Field> allFields = [.. scenario.Fields];
        if (recipe.ExtraFields is not null)
        {
            allFields.AddRange(recipe.ExtraFields(random));
        }

        string template = phrases.Pick(recipe.Intent.Name, scenario.Situation, random);
        string output = Spintax.Expand(template, random);

        // Même garde-fou qu'au module 2 : une phrase fautive arrête tout.
        string? problem = Markers.FindProblem(output, DatasetBuilder.AllowedMarkers(scenario));
        if (problem is not null)
        {
            throw new InvalidOperationException(
                $"Intention « {recipe.Intent.Name} », situation [{scenario.Situation}] : la phrase « {output} » {problem}.");
        }

        // ---- Répartir les champs entre la demande et les outils --------------------------------
        // Un champ « appartient » à un outil s'il fait partie de ce que l'outil rend.
        // Les autres (ex. min, raison) viennent toujours de la demande.
        HashSet<string> toolFields = [.. recipe.Tools.SelectMany(tool => tool.ResultFields)];
        List<Field> requestFields = [.. allFields.Where(field => !toolFields.Contains(field.Name))];
        var turns = new List<ToolTurn>();

        foreach (ToolSpec tool in recipe.Tools)
        {
            // Ce que cet outil rendrait ici : ses champs, dans SON ordre, quand ils existent
            // (stop_pomodoro ne rend « pause » que si le Pomodoro est allé au bout).
            List<Field> results = [.. tool.ResultFields
                .Where(name => allFields.Any(field => field.Name == name))
                .Select(name => allFields.First(field => field.Name == name))];

            bool alreadyKnown = !tool.IsAction && random.Next(100) < AlreadyKnownPercent;
            if (alreadyKnown)
            {
                // L'information est dans la demande : le modèle ne doit PAS appeler l'outil.
                requestFields.AddRange(results);
                continue;
            }

            // L'argument de l'appel est recopié d'un champ de la demande (la durée d'un Pomodoro).
            string argument = tool.ArgumentField is null ? string.Empty : allFields.Text(tool.ArgumentField);
            turns.Add(new ToolTurn(new ToolCall(tool.Name, argument), AgentFormat.FormatResult(results)));
        }

        var canonical = new Example(
            recipe.Intent.Name,
            scenario.Situation,
            ExampleFormat.FormatInput(recipe.Intent.Name, allFields),
            output);

        return new AgentExample(canonical, ExampleFormat.FormatInput(recipe.Intent.Name, requestFields), turns);
    }

    /// <summary>Fabrique <paramref name="count"/> exemples. Même graine = mêmes exemples, dans le même ordre.</summary>
    public IEnumerable<AgentExample> Generate(int count, int seed)
    {
        var random = new Random(seed);
        for (int i = 0; i < count; i++)
        {
            yield return Next(random);
        }
    }
}
