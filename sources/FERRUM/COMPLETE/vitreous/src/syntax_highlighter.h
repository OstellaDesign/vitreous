/*
 * SYNTAX HIGHLIGHTER -- Token-based code coloring
 * Custom lexer that produces styled spans for QPainter rendering.
 * Supports C/C++, Python, JavaScript, JSON, GLSL, Batch, and plain text.
 * Colors from ARMISTICE_PALETTE (matches Python ArmisticeDarkStyle).
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef SYNTAX_HIGHLIGHTER_H
#define SYNTAX_HIGHLIGHTER_H

#include <QString>
#include <QColor>
#include <QList>

struct StyledSpan {
    QString text;
    QColor  color;
    bool    bold;
    bool    italic;
};

enum class LexerType {
    PLAIN, C, PYTHON, JAVASCRIPT, JSON, GLSL, BATCH, XML
};

class SyntaxHighlighter {
public:
    // Auto-detect language from file extension
    static LexerType detectLanguage(const QString& filename);

    // Tokenize a single line into styled spans
    static QList<StyledSpan> tokenize(const QString& line, LexerType lang);

    // Dark mode palette (matches Python ArmisticeDarkStyle)
    struct DarkPalette {
        static QColor keyword();     // FULMEN
        static QColor string();      // VENENUM
        static QColor number();      // SERUM
        static QColor comment();     // DIM (italic)
        static QColor function();    // OPHANIM
        static QColor type();        // STASIS
        static QColor preprocessor();// FORNAX
        static QColor operator_();   // ARGENT
        static QColor text();        // PRUINA
        static QColor constant();    // VISCERA
    };

    // Light mode palette (matches Python ArmisticeLightStyle)
    struct LightPalette {
        static QColor keyword();     // ACHERON
        static QColor string();      // LETHE
        static QColor number();      // NYX
        static QColor comment();     // OBOLUS (italic)
        static QColor function();    // ACHERON
        static QColor type();        // NYX
        static QColor preprocessor();// FORNAX
        static QColor operator_();   // COCYTUS
        static QColor text();        // SERAPH
        static QColor constant();    // VISCERA
    };
};

#endif
