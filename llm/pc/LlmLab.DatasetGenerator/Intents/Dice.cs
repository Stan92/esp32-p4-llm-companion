namespace LlmLab.DatasetGenerator.Intents;

/// <summary>Petits tirages au sort partagés par les intentions.</summary>
internal static class Dice
{
    /// <summary>Entier entre <paramref name="min"/> et <paramref name="max"/>, bornes COMPRISES.</summary>
    /// <remarks><c>Random.Next(a, b)</c> exclut <c>b</c> : d'où le « + 1 », source classique d'erreurs.</remarks>
    public static int Between(Random random, int min, int max) => random.Next(min, max + 1);

    /// <summary>Multiple de <paramref name="step"/> entre <paramref name="min"/> et <paramref name="max"/> compris.</summary>
    public static int Stepped(Random random, int min, int max, int step) =>
        min + (step * random.Next(((max - min) / step) + 1));

    /// <summary>Un élément de la liste, au hasard.</summary>
    public static T Pick<T>(Random random, IReadOnlyList<T> items) => items[random.Next(items.Count)];
}
