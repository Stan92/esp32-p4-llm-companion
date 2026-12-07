using System.Text;

namespace LlmLab.Agent;

/// <summary>Type de protection d'un réseau Wi-Fi, tel que la carte en a besoin.</summary>
public enum WifiSecurity
{
    /// <summary>Réseau ouvert : aucun mot de passe.</summary>
    Open,

    /// <summary>Réseau protégé par mot de passe (WPA, WPA2 ou WPA3 : la carte choisit elle-même).</summary>
    Password,
}

/// <summary>Ce qu'un code QR de partage Wi-Fi contient d'utile.</summary>
/// <param name="Ssid">Le nom du réseau.</param>
/// <param name="Password">Le mot de passe (vide pour un réseau ouvert). Ne jamais l'écrire dans un journal.</param>
/// <param name="Security">Réseau ouvert ou protégé.</param>
/// <param name="Hidden">Vrai si le réseau ne diffuse pas son nom (champ <c>H:true</c>).</param>
public sealed record WifiCredentials(string Ssid, string Password, WifiSecurity Security, bool Hidden);

/// <summary>
/// Lit le texte d'un code QR de partage Wi-Fi, celui qu'un téléphone affiche pour inviter
/// quelqu'un sur son réseau.
/// <para>
/// Forme du texte : <c>WIFI:T:WPA;S:NomDuReseau;P:MotDePasse;;</c>. C'est une suite de champs
/// « lettre:valeur » séparés par des points-virgules, dans un ordre quelconque :
/// <c>T</c> = type de sécurité, <c>S</c> = nom du réseau, <c>P</c> = mot de passe, <c>H</c> = réseau caché.
/// Dans une valeur, les caractères spéciaux (<c>; , : \ "</c>) sont précédés d'une barre oblique inverse.
/// </para>
/// <para>
/// Cette classe est la RÉFÉRENCE : le firmware en contient une traduction C++
/// (<c>components/wifi/WifiQrParser.cpp</c>). Toute modification se fait des deux côtés.
/// </para>
/// <para>
/// Règle de sécurité : aucun message d'erreur ne contient le mot de passe, ni même le texte du code.
/// </para>
/// </summary>
public static class WifiQrParser
{
    /// <summary>Tout code QR de partage Wi-Fi commence par ces cinq caractères.</summary>
    public const string Prefix = "WIFI:";

    /// <summary>Longueur maximale d'un nom de réseau, en octets UTF-8 (norme Wi-Fi).</summary>
    public const int MaxSsidBytes = 32;

    /// <summary>Longueur minimale d'un mot de passe WPA, en octets.</summary>
    public const int MinPasswordBytes = 8;

    /// <summary>Longueur maximale : 63 caractères, ou 64 chiffres hexadécimaux (clé déjà calculée).</summary>
    public const int MaxPasswordBytes = 64;

    /// <summary>Indique si un texte lu dans un code QR est un partage Wi-Fi (sans l'analyser).</summary>
    public static bool IsWifiQr(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        return text.StartsWith(Prefix, StringComparison.Ordinal);
    }

    /// <summary>
    /// Extrait le réseau et le mot de passe du texte d'un code QR.
    /// </summary>
    /// <param name="text">Le texte décodé du code QR.</param>
    /// <param name="credentials">Le résultat, ou <c>null</c> en cas d'échec.</param>
    /// <param name="problem">La raison de l'échec (sans le mot de passe), ou une chaîne vide.</param>
    /// <returns>Vrai si le texte décrit un réseau utilisable.</returns>
    public static bool TryParse(string text, out WifiCredentials? credentials, out string problem)
    {
        ArgumentNullException.ThrowIfNull(text);
        credentials = null;

        if (!IsWifiQr(text))
        {
            problem = "le texte ne commence pas par WIFI:";
            return false;
        }

        // Les valeurs trouvées. "null" = champ absent du code.
        string? type = null;
        string? ssid = null;
        string? password = null;
        string? hidden = null;

        // Parcours caractère par caractère, après le préfixe. On ne peut pas faire un simple
        // Split(';') : un point-virgule précédé d'une barre oblique inverse fait partie de la valeur.
        int position = Prefix.Length;
        while (position < text.Length)
        {
            // Un champ vide (le « ;; » final, par exemple) : on passe.
            if (text[position] == ';')
            {
                position++;
                continue;
            }

            // Le nom du champ : tout ce qui précède le premier « : ».
            int colon = text.IndexOf(':', position);
            if (colon < 0)
            {
                problem = "champ sans deux-points";
                return false;
            }

            string key = text[position..colon];
            position = colon + 1;

            // La valeur : jusqu'au prochain « ; » NON précédé d'une barre oblique inverse.
            var value = new StringBuilder();
            bool closed = false;
            while (position < text.Length)
            {
                char c = text[position++];
                if (c == '\\')
                {
                    // Barre oblique inverse : le caractère suivant est pris tel quel.
                    if (position >= text.Length)
                    {
                        problem = "barre oblique inverse en fin de texte";
                        return false;
                    }

                    value.Append(text[position++]);
                }
                else if (c == ';')
                {
                    closed = true;
                    break;
                }
                else
                {
                    value.Append(c);
                }
            }

            // Tolérance : certains générateurs oublient le « ; » du dernier champ.
            _ = closed;

            // Un même champ deux fois : code douteux, on refuse plutôt que de choisir.
            switch (key)
            {
                case "T":
                    if (type is not null) { problem = "champ T en double"; return false; }
                    type = value.ToString();
                    break;
                case "S":
                    if (ssid is not null) { problem = "champ S en double"; return false; }
                    ssid = value.ToString();
                    break;
                case "P":
                    if (password is not null) { problem = "champ P en double"; return false; }
                    password = value.ToString();
                    break;
                case "H":
                    if (hidden is not null) { problem = "champ H en double"; return false; }
                    hidden = value.ToString();
                    break;
                default:
                    // Champs inconnus (E, A, I… des réseaux d'entreprise) : ignorés.
                    break;
            }
        }

        // --- Le nom du réseau ---
        if (string.IsNullOrEmpty(ssid))
        {
            problem = "nom de réseau absent";
            return false;
        }

        // La norme se compte en OCTETS : un « é » en prend deux en UTF-8.
        if (Encoding.UTF8.GetByteCount(ssid) > MaxSsidBytes)
        {
            problem = "nom de réseau trop long";
            return false;
        }

        // --- Le type de sécurité ---
        // Absent, vide ou « nopass » = réseau ouvert. WPA, WPA2, SAE (WPA3)… = mot de passe.
        // WEP est refusé : protection périmée, que la carte n'a pas à accepter.
        string kind = (type ?? string.Empty).ToUpperInvariant();
        WifiSecurity security;
        if (kind is "" or "NOPASS")
        {
            security = WifiSecurity.Open;
        }
        else if (kind == "WEP")
        {
            problem = "sécurité WEP non acceptée";
            return false;
        }
        else if (kind is "WPA" or "WPA2" or "WPA3" or "SAE" or "WPA2-EAP" or "WPA/WPA2")
        {
            if (kind == "WPA2-EAP")
            {
                problem = "réseau d'entreprise non accepté";
                return false;
            }

            security = WifiSecurity.Password;
        }
        else
        {
            problem = "type de sécurité inconnu";
            return false;
        }

        // --- Le mot de passe ---
        password ??= string.Empty;
        if (security == WifiSecurity.Open)
        {
            // Un réseau ouvert ne porte pas de mot de passe : on l'ignore s'il y en a un.
            password = string.Empty;
        }
        else
        {
            int bytes = Encoding.UTF8.GetByteCount(password);
            if (bytes < MinPasswordBytes)
            {
                problem = "mot de passe trop court";
                return false;
            }

            if (bytes > MaxPasswordBytes)
            {
                problem = "mot de passe trop long";
                return false;
            }
        }

        credentials = new WifiCredentials(ssid, password, security, string.Equals(hidden, "true", StringComparison.OrdinalIgnoreCase));
        problem = string.Empty;
        return true;
    }
}
