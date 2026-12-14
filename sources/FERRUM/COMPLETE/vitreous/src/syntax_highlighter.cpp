/*
 * SYNTAX HIGHLIGHTER -- Implementation
 * Simple state-machine lexer. No regex dependency.
 */

#include "syntax_highlighter.h"
#include "armistice/armistice_theme.h"
#include <QFileInfo>
#include <QSet>

// ── Palettes ──────────────────────────────────────────────────────────

QColor SyntaxHighlighter::DarkPalette::keyword()      { return Armistice::Palette::FULMEN; }
QColor SyntaxHighlighter::DarkPalette::string()        { return Armistice::Palette::VENENUM; }
QColor SyntaxHighlighter::DarkPalette::number()        { return Armistice::Palette::SERUM; }
QColor SyntaxHighlighter::DarkPalette::comment()       { return Armistice::Theme::DIM; }
QColor SyntaxHighlighter::DarkPalette::function()      { return Armistice::Palette::OPHANIM; }
QColor SyntaxHighlighter::DarkPalette::type()          { return Armistice::Palette::STASIS; }
QColor SyntaxHighlighter::DarkPalette::preprocessor()  { return Armistice::Palette::FORNAX; }
QColor SyntaxHighlighter::DarkPalette::operator_()     { return Armistice::Palette::ARGENT; }
QColor SyntaxHighlighter::DarkPalette::text()          { return Armistice::Palette::PRUINA; }
QColor SyntaxHighlighter::DarkPalette::constant()      { return Armistice::Palette::VISCERA; }

QColor SyntaxHighlighter::LightPalette::keyword()      { return Armistice::Palette::ACHERON; }
QColor SyntaxHighlighter::LightPalette::string()        { return Armistice::Palette::LETHE; }
QColor SyntaxHighlighter::LightPalette::number()        { return Armistice::Palette::NYX; }
QColor SyntaxHighlighter::LightPalette::comment()       { return Armistice::Palette::OBOLUS; }
QColor SyntaxHighlighter::LightPalette::function()      { return Armistice::Palette::ACHERON; }
QColor SyntaxHighlighter::LightPalette::type()          { return Armistice::Palette::NYX; }
QColor SyntaxHighlighter::LightPalette::preprocessor()  { return Armistice::Palette::FORNAX; }
QColor SyntaxHighlighter::LightPalette::operator_()     { return Armistice::Palette::COCYTUS; }
QColor SyntaxHighlighter::LightPalette::text()          { return QColor("#110C11"); }
QColor SyntaxHighlighter::LightPalette::constant()      { return Armistice::Palette::VISCERA; }

// ── Language Detection ────────────────────────────────────────────────

LexerType SyntaxHighlighter::detectLanguage(const QString& filename) {
    QString ext = QFileInfo(filename).suffix().toLower();
    if (ext == "c" || ext == "h" || ext == "cpp" || ext == "hpp" || ext == "cc" || ext == "cxx")
        return LexerType::C;
    if (ext == "py" || ext == "pyw")
        return LexerType::PYTHON;
    if (ext == "js" || ext == "ts" || ext == "jsx" || ext == "tsx")
        return LexerType::JAVASCRIPT;
    if (ext == "json")
        return LexerType::JSON;
    if (ext == "glsl" || ext == "vert" || ext == "frag" || ext == "hlsl")
        return LexerType::GLSL;
    if (ext == "bat" || ext == "cmd" || ext == "sh" || ext == "ps1")
        return LexerType::BATCH;
    if (ext == "xml" || ext == "html" || ext == "htm" || ext == "svg")
        return LexerType::XML;
    return LexerType::PLAIN;
}

// ── Keyword Sets ──────────────────────────────────────────────────────

static const QSet<QString> C_KEYWORDS = {
    "auto", "break", "case", "char", "const", "continue", "default", "do",
    "double", "else", "enum", "extern", "float", "for", "goto", "if",
    "inline", "int", "long", "register", "restrict", "return", "short",
    "signed", "sizeof", "static", "struct", "switch", "typedef", "union",
    "unsigned", "void", "volatile", "while",
    // C++ additions
    "class", "namespace", "template", "typename", "virtual", "override",
    "public", "private", "protected", "new", "delete", "this", "nullptr",
    "true", "false", "try", "catch", "throw", "using", "constexpr",
    "noexcept", "explicit", "operator", "friend",
};

static const QSet<QString> C_TYPES = {
    "int", "char", "float", "double", "void", "long", "short", "unsigned",
    "signed", "bool", "size_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
    "int8_t", "int16_t", "int32_t", "int64_t", "FILE", "NULL",
    "QString", "QColor", "QWidget", "QMainWindow", "QLabel", "QPainter",
    "QPixmap", "QImage", "QTimer",
};

static const QSet<QString> PY_KEYWORDS = {
    "False", "None", "True", "and", "as", "assert", "async", "await",
    "break", "class", "continue", "def", "del", "elif", "else", "except",
    "finally", "for", "from", "global", "if", "import", "in", "is",
    "lambda", "nonlocal", "not", "or", "pass", "raise", "return",
    "try", "while", "with", "yield",
};

static const QSet<QString> JS_KEYWORDS = {
    "break", "case", "catch", "class", "const", "continue", "debugger",
    "default", "delete", "do", "else", "export", "extends", "finally",
    "for", "function", "if", "import", "in", "instanceof", "let", "new",
    "of", "return", "super", "switch", "this", "throw", "try", "typeof",
    "var", "void", "while", "with", "yield", "async", "await",
    "true", "false", "null", "undefined",
};

static const QSet<QString> GLSL_KEYWORDS = {
    "attribute", "varying", "uniform", "in", "out", "inout",
    "float", "int", "bool", "void", "vec2", "vec3", "vec4",
    "mat2", "mat3", "mat4", "sampler2D", "samplerCube",
    "if", "else", "for", "while", "do", "break", "continue", "return",
    "discard", "struct", "const", "precision", "highp", "mediump", "lowp",
};

// ── Tokenizer ─────────────────────────────────────────────────────────

static bool isWordChar(QChar c) {
    return c.isLetterOrNumber() || c == '_';
}

QList<StyledSpan> SyntaxHighlighter::tokenize(const QString& line, LexerType lang) {
    QList<StyledSpan> spans;
    using DP = DarkPalette;

    if (lang == LexerType::PLAIN) {
        spans.append({line, DP::text(), false, false});
        return spans;
    }

    const QSet<QString>* keywords = nullptr;
    const QSet<QString>* types = nullptr;
    QString lineComment = "//";
    QChar stringChars[] = {'"', '\''};
    int nStringChars = 2;
    bool hasPreprocessor = false;

    switch (lang) {
        case LexerType::C:
        case LexerType::GLSL:
            keywords = (lang == LexerType::GLSL) ? &GLSL_KEYWORDS : &C_KEYWORDS;
            types = &C_TYPES;
            hasPreprocessor = true;
            break;
        case LexerType::PYTHON:
            keywords = &PY_KEYWORDS;
            lineComment = "#";
            break;
        case LexerType::JAVASCRIPT:
            keywords = &JS_KEYWORDS;
            break;
        case LexerType::JSON:
            break;
        case LexerType::BATCH:
            lineComment = "REM";
            break;
        case LexerType::XML:
            lineComment = "<!--"; // simplified
            break;
        default: break;
    }

    int i = 0;
    int len = line.length();

    while (i < len) {
        QChar c = line[i];

        // Preprocessor (#include, #define, etc.)
        if (hasPreprocessor && c == '#' && spans.isEmpty()) {
            spans.append({line.mid(i), DP::preprocessor(), true, false});
            break;
        }

        // Line comment
        if (!lineComment.isEmpty() && line.mid(i).startsWith(lineComment)) {
            spans.append({line.mid(i), DP::comment(), false, true});
            break;
        }

        // String literal
        if (c == '"' || c == '\'') {
            QChar quote = c;
            int start = i;
            i++;
            while (i < len && line[i] != quote) {
                if (line[i] == '\\') i++;  // skip escaped char
                i++;
            }
            if (i < len) i++;  // consume closing quote
            spans.append({line.mid(start, i - start), DP::string(), false, false});
            continue;
        }

        // Number
        if (c.isDigit() || (c == '.' && i + 1 < len && line[i + 1].isDigit())) {
            int start = i;
            while (i < len && (line[i].isDigit() || line[i] == '.' ||
                               line[i] == 'x' || line[i] == 'X' ||
                               line[i] == 'e' || line[i] == 'E' ||
                               line[i] == 'f' || line[i] == 'F' ||
                               (line[i] >= 'a' && line[i] <= 'f') ||
                               (line[i] >= 'A' && line[i] <= 'F')))
                i++;
            spans.append({line.mid(start, i - start), DP::number(), false, false});
            continue;
        }

        // Word (keyword, type, identifier)
        if (isWordChar(c)) {
            int start = i;
            while (i < len && isWordChar(line[i])) i++;
            QString word = line.mid(start, i - start);

            if (keywords && keywords->contains(word)) {
                spans.append({word, DP::keyword(), true, false});
            } else if (types && types->contains(word)) {
                spans.append({word, DP::type(), false, false});
            } else if (i < len && line[i] == '(') {
                // Function call
                spans.append({word, DP::function(), false, false});
            } else if (word.toUpper() == word && word.length() > 1 && word[0].isLetter()) {
                // ALL_CAPS = constant
                spans.append({word, DP::constant(), false, false});
            } else {
                spans.append({word, DP::text(), false, false});
            }
            continue;
        }

        // Operator / punctuation
        if (QString("{}[]()=+-*/<>!&|^~%.,;:?").contains(c)) {
            spans.append({QString(c), DP::operator_(), false, false});
            i++;
            continue;
        }

        // Whitespace / other
        int start = i;
        while (i < len && !isWordChar(line[i]) && line[i] != '"' && line[i] != '\'' &&
               line[i] != '#' && !QString("{}[]()=+-*/<>!&|^~%.,;:?").contains(line[i]))
            i++;
        if (i > start)
            spans.append({line.mid(start, i - start), DP::text(), false, false});
        else
            i++;  // safety: always advance
    }

    return spans;
}
