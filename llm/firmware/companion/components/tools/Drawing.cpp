// ============================================================================
// Drawing.cpp — Un dessin envoyé à la carte, sous forme de traits
// ============================================================================
#include "Drawing.h"

namespace companion::tools {

    namespace {

        // La valeur d'un chiffre hexadécimal (0-9, a-f, A-F), ou -1.
        int HexValue(char c)
        {
            if (c >= '0' && c <= '9')
            {
                return c - '0';
            }
            if (c >= 'a' && c <= 'f')
            {
                return c - 'a' + 10;
            }
            if (c >= 'A' && c <= 'F')
            {
                return c - 'A' + 10;
            }

            return -1;
        }

        // Lit deux chiffres hexadécimaux à "position". false s'ils n'en sont pas.
        bool ReadByte(std::string_view text, size_t position, uint8_t& value)
        {
            const int high = HexValue(text[position]);
            const int low = HexValue(text[position + 1]);
            if (high < 0 || low < 0)
            {
                return false;
            }

            value = static_cast<uint8_t>(high * 16 + low);
            return true;
        }

        // Lit un trait : un chiffre de couleur, puis des points de quatre caractères.
        bool DecodeStroke(std::string_view text, DrawingStroke& stroke)
        {
            // Un caractère de couleur, puis un nombre entier de points, au moins un.
            if (text.size() < 5 || (text.size() - 1) % 4 != 0)
            {
                return false;
            }

            stroke.color = text[0] - '0';
            if (stroke.color < 0 || stroke.color >= kDrawingColors)
            {
                return false;
            }

            for (size_t position = 1; position < text.size(); position += 4)
            {
                DrawingPoint point;
                if (!ReadByte(text, position, point.x) || !ReadByte(text, position + 2, point.y))
                {
                    return false;
                }

                stroke.points.push_back(point);
            }

            return true;
        }
    }

    bool DecodeDrawing(std::string_view text, std::vector<DrawingStroke>& strokes)
    {
        strokes.clear();
        size_t points = 0;
        size_t start = 0;
        while (start <= text.size())
        {
            size_t end = text.find('.', start);
            if (end == std::string_view::npos)
            {
                end = text.size();
            }

            DrawingStroke stroke;
            if (!DecodeStroke(text.substr(start, end - start), stroke))
            {
                strokes.clear();
                return false;
            }

            points += stroke.points.size();
            strokes.push_back(std::move(stroke));
            if (strokes.size() > static_cast<size_t>(kDrawingMaxStrokes) || points > static_cast<size_t>(kDrawingMaxPoints))
            {
                strokes.clear();
                return false;
            }

            start = end + 1;
            if (end == text.size())
            {
                break;
            }
        }

        return !strokes.empty();
    }

} // namespace companion::tools
