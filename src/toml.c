/*
 * A small TOML-subset parser for the plugin's config file.
 *
 * No allocation, no C library, no floating point. Reads are bounded by the buffer's NUL: every
 * loop stops at it, and lookahead only goes past a character once it is known not to be NUL.
 * The only writes are string values decoded over themselves, which never grow.
 */
#include "toml.h"

#define LLONG_MAX_AS_ULL 0x7FFFFFFFFFFFFFFFULL
#define LLONG_MIN_MAGNITUDE 0x8000000000000000ULL

typedef struct
{
    char *p;
    int line;
    const char *message;
} Parser;

static int IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

static int IsBareKeyChar(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || IsDigit(c) || c == '_' || c == '-';
}

/* Control characters, which TOML doesn't allow in strings or comments: all but tab */
static int IsControl(char c)
{
    unsigned char u = (unsigned char)c;
    return (u < 0x20 && u != '\t') || u == 0x7F;
}

static void SkipSpaces(Parser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t')
        ps->p++;
}

/* Descriptive error strings are ~1.2 KB. Ship them only where asked (host tests); a release build
 * carries a short per-code tag instead. See the Fail macro below. */
#ifndef TOML_ERROR_MESSAGES
#define TOML_ERROR_MESSAGES 0
#endif

#if !TOML_ERROR_MESSAGES
static const char *CodeTag(TOMLResult result)
{
    switch (result)
    {
    case TOML_ERR_ARGS:        return "bad arguments";
    case TOML_ERR_SYNTAX:      return "syntax error";
    case TOML_ERR_UNSUPPORTED: return "unsupported";
    case TOML_ERR_NO_SECTION:  return "no [section]";
    case TOML_ERR_STRING:      return "bad string";
    case TOML_ERR_DUPLICATE:   return "duplicate key";
    case TOML_ERR_TYPE:        return "wrong type";
    case TOML_ERR_RANGE:       return "out of range";
    default:                   return "error";
    }
}
#endif

static TOMLResult FailAt(Parser *ps, TOMLResult result, const char *message)
{
#if TOML_ERROR_MESSAGES
    ps->message = message;
#else
    (void)message;
    ps->message = CodeTag(result);
#endif
    return result;
}

/* Call sites read as Fail(ps, code, "why"). In a release build the macro drops the literal before
 * it compiles, so the descriptive strings never reach the binary. */
#if TOML_ERROR_MESSAGES
#define Fail(ps, code, msg) FailAt((ps), (code), (msg))
#else
#define Fail(ps, code, msg) FailAt((ps), (code), 0)
#endif

/* The value of c as a digit of base, or -1 */
static int DigitValue(char c, unsigned base)
{
    int d;
    if (IsDigit(c))
        d = c - '0';
    else if (c >= 'a' && c <= 'f')
        d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
        d = c - 'A' + 10;
    else
        return -1;
    return (unsigned)d < base ? d : -1;
}

/* Whether the len characters at s, which have no NUL, are all of the NUL-terminated name */
static int NameIs(const char *name, const char *s, int len)
{
    int i;
    for (i = 0; i < len; i++)
        if (name[i] != s[i])
            return 0;
    return name[len] == '\0';
}

/* After a header or a value: spaces, a comment, then the end of the line or of the buffer */
static TOMLResult LineEnd(Parser *ps)
{
    SkipSpaces(ps);
    if (*ps->p == '#')
    {
        ps->p++;
        while (*ps->p && *ps->p != '\n' && *ps->p != '\r')
        {
            if (IsControl(*ps->p))
                return Fail(ps, TOML_ERR_SYNTAX, "control character in a comment");
            ps->p++;
        }
    }
    if (*ps->p == '\0' || *ps->p == '\n')
        return TOML_OK;
    if (*ps->p == '\r')
        return ps->p[1] == '\n' ? TOML_OK : Fail(ps, TOML_ERR_SYNTAX, "carriage return without a newline");
    return Fail(ps, TOML_ERR_SYNTAX, "unexpected text at the end of the line");
}

/* Writes code point cp as UTF-8 at *w, which has room: an escape is longer than its encoding */
static char *PutUtf8(char *w, unsigned long cp)
{
    if (cp < 0x80)
    {
        *w++ = (char)cp;
    }
    else if (cp < 0x800)
    {
        *w++ = (char)(0xC0 | (cp >> 6));
        *w++ = (char)(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        *w++ = (char)(0xE0 | (cp >> 12));
        *w++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *w++ = (char)(0x80 | (cp & 0x3F));
    }
    else
    {
        *w++ = (char)(0xF0 | (cp >> 18));
        *w++ = (char)(0x80 | ((cp >> 12) & 0x3F));
        *w++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *w++ = (char)(0x80 | (cp & 0x3F));
    }
    return w;
}

/* A "basic string", at its opening quote: decodes it over itself and NUL-terminates it */
static TOMLResult BasicString(Parser *ps, char **value)
{
    char *r = ps->p + 1;
    char *w = r;
    if (r[0] == '"' && r[1] == '"')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "multi-line strings are not supported");
    *value = w;
    for (;;)
    {
        char c = *r;
        if (c == '"')
            break;
        if (c == '\0' || c == '\n' || c == '\r')
            return Fail(ps, TOML_ERR_STRING, "unterminated string");
        if (IsControl(c))
            return Fail(ps, TOML_ERR_STRING, "control character in a string");
        if (c != '\\')
        {
            *w++ = c;
            r++;
            continue;
        }
        r++; /* the escape's letter: at worst the NUL, which is refused below */
        switch (*r)
        {
        case 'b': *w++ = '\b'; break;
        case 't': *w++ = '\t'; break;
        case 'n': *w++ = '\n'; break;
        case 'f': *w++ = '\f'; break;
        case 'r': *w++ = '\r'; break;
        case '"': *w++ = '"'; break;
        case '\\': *w++ = '\\'; break;
        case 'u':
        case 'U':
        {
            int digits = *r == 'u' ? 4 : 8;
            unsigned long cp = 0;
            int i;
            for (i = 0; i < digits; i++)
            {
                /* Stops at the NUL, which isn't a hex digit */
                int d = DigitValue(r[1], 16);
                if (d < 0)
                    return Fail(ps, TOML_ERR_STRING, "\\u needs 4 hex digits, \\U 8");
                r++;
                if (cp > 0x10FFFF)
                    continue; /* already out of range: don't let it wrap */
                cp = (cp << 4) | (unsigned long)d;
            }
            if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                return Fail(ps, TOML_ERR_STRING, "invalid unicode escape");
            w = PutUtf8(w, cp);
            break;
        }
        default:
            return Fail(ps, TOML_ERR_STRING, "unknown escape in a string");
        }
        r++;
    }
    *w = '\0'; /* at or before the closing quote */
    ps->p = r + 1;
    return TOML_OK;
}

/* A 'literal string', at its opening quote: NUL-terminates it over its closing quote */
static TOMLResult LiteralString(Parser *ps, char **value)
{
    char *r = ps->p + 1;
    if (r[0] == '\'' && r[1] == '\'')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "multi-line strings are not supported");
    *value = r;
    for (;;)
    {
        char c = *r;
        if (c == '\'')
            break;
        if (c == '\0' || c == '\n' || c == '\r')
            return Fail(ps, TOML_ERR_STRING, "unterminated string");
        if (IsControl(c))
            return Fail(ps, TOML_ERR_STRING, "control character in a string");
        r++;
    }
    *r = '\0';
    ps->p = r + 1;
    return TOML_OK;
}

/* An integer, at its sign or first digit */
static TOMLResult Integer(Parser *ps, long long *value)
{
    char *p = ps->p;
    unsigned base = 10;
    unsigned long long limit = 922337203685477580ULL; /* 2^63 / base, so acc * base + d fits */
    unsigned long long acc = 0;
    int negative = 0, sign = 0, digits = 0, overflow = 0, underscore = 0;
    char first;

    if (*p == '+' || *p == '-')
    {
        negative = *p == '-';
        sign = 1;
        p++;
    }
    if (*p == 'i' || *p == 'n')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "floats are not supported");
    if (!IsDigit(*p))
        return Fail(ps, TOML_ERR_SYNTAX, "expected a value");
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'o' || p[1] == 'b'))
    {
        if (sign)
            return Fail(ps, TOML_ERR_SYNTAX, "hex, octal and binary numbers can't have a sign");
        base = p[1] == 'x' ? 16 : p[1] == 'o' ? 8 : 2;
        limit = base == 16 ? 0x0800000000000000ULL : base == 8 ? 0x1000000000000000ULL : 0x4000000000000000ULL;
        p += 2;
    }
    first = *p;
    for (;;)
    {
        int d;
        if (*p == '_')
        {
            if (!digits || underscore)
                return Fail(ps, TOML_ERR_SYNTAX, "_ must be between digits");
            underscore = 1;
            p++;
            continue;
        }
        d = DigitValue(*p, base);
        if (d < 0)
            break;
        if (acc > limit)
            overflow = 1;
        else
            acc = acc * base + (unsigned)d;
        if (acc > LLONG_MIN_MAGNITUDE)
            overflow = 1;
        digits++;
        underscore = 0;
        p++;
    }
    if (underscore)
        return Fail(ps, TOML_ERR_SYNTAX, "_ must be between digits");
    if (base == 10 && (*p == '.' || *p == 'e' || *p == 'E'))
        return Fail(ps, TOML_ERR_UNSUPPORTED, "floats are not supported");
    if (base == 10 && !sign && (*p == '-' || *p == ':'))
        return Fail(ps, TOML_ERR_UNSUPPORTED, "dates and times are not supported");
    if (!digits || IsBareKeyChar(*p) || *p == '.' || *p == '+')
        return Fail(ps, TOML_ERR_SYNTAX, "invalid number");
    if (base == 10 && first == '0' && digits > 1)
        return Fail(ps, TOML_ERR_SYNTAX, "leading zeros are not allowed");
    if (overflow || (!negative && acc > LLONG_MAX_AS_ULL))
        return Fail(ps, TOML_ERR_RANGE, "integer out of range");

    if (!negative)
        *value = (long long)acc;
    else if (acc == LLONG_MIN_MAGNITUDE)
        *value = -(long long)LLONG_MAX_AS_ULL - 1;
    else
        *value = -(long long)acc;
    ps->p = p;
    return TOML_OK;
}

/* Whether word is at p, followed by something that can end a value */
static int WordAt(const char *p, const char *word)
{
    while (*word)
        if (*p++ != *word++)
            return 0;
    return !IsBareKeyChar(*p) && *p != '.';
}

/* [section], at the [ */
static TOMLResult Header(Parser *ps, const char **section, int *sectionLen)
{
    char *start;
    ps->p++;
    if (*ps->p == '[')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "arrays of tables ([[...]]) are not supported");
    SkipSpaces(ps);
    if (*ps->p == '"' || *ps->p == '\'')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "quoted section names are not supported");
    start = ps->p;
    while (IsBareKeyChar(*ps->p))
        ps->p++;
    if (ps->p == start)
        return Fail(ps, TOML_ERR_SYNTAX, "expected a section name");
    *section = start;
    *sectionLen = (int)(ps->p - start);
    SkipSpaces(ps);
    if (*ps->p == '.')
        return Fail(ps, TOML_ERR_UNSUPPORTED, "dotted section names are not supported");
    if (*ps->p != ']')
        return Fail(ps, TOML_ERR_SYNTAX, "expected ] after the section name");
    ps->p++;
    return TOML_OK;
}

TOMLResult TOMLParse(char *buf, const TOMLKey *keys, int count, TOMLError *error)
{
    Parser ps;
    TOMLResult result = TOML_OK;
    const char *section = 0;
    int sectionLen = 0;
    /* Which of the table's keys were met, 32 per word: scalars, so no stack array */
    unsigned long seenLow = 0, seenHigh = 0;
    int i;

    ps.p = buf;
    ps.line = 0;
    ps.message = "";

    if (!buf || count < 0 || count > TOML_MAX_KEYS || (count && !keys))
    {
        result = Fail(&ps, TOML_ERR_ARGS, "bad arguments");
        goto done;
    }
    for (i = 0; i < count; i++)
    {
        if (!keys[i].section || !keys[i].key || !keys[i].dest ||
            (keys[i].type != TOML_STRING && keys[i].type != TOML_BOOL && keys[i].type != TOML_INT))
        {
            result = Fail(&ps, TOML_ERR_ARGS, "bad key table entry");
            goto done;
        }
    }

    ps.line = 1;
    if ((unsigned char)ps.p[0] == 0xEF && (unsigned char)ps.p[1] == 0xBB && (unsigned char)ps.p[2] == 0xBF)
        ps.p += 3;

    for (;;)
    {
        char c;
        SkipSpaces(&ps);
        c = *ps.p;
        if (c == '[')
        {
            result = Header(&ps, &section, &sectionLen);
        }
        else if (IsBareKeyChar(c))
        {
            const char *key = ps.p;
            int keyLen, match = -1;
            TOMLType type = TOML_STRING;
            char *string = 0;
            long long integer = 0;

            if (!section)
            {
                result = Fail(&ps, TOML_ERR_NO_SECTION, "key before any [section]");
                goto done;
            }
            while (IsBareKeyChar(*ps.p))
                ps.p++;
            keyLen = (int)(ps.p - key);
            SkipSpaces(&ps);
            if (*ps.p == '.')
            {
                result = Fail(&ps, TOML_ERR_UNSUPPORTED, "dotted keys are not supported");
                goto done;
            }
            if (*ps.p != '=')
            {
                result = Fail(&ps, TOML_ERR_SYNTAX, "expected = after the key");
                goto done;
            }
            ps.p++;
            SkipSpaces(&ps);

            c = *ps.p;
            if (c == '"')
            {
                type = TOML_STRING;
                result = BasicString(&ps, &string);
            }
            else if (c == '\'')
            {
                type = TOML_STRING;
                result = LiteralString(&ps, &string);
            }
            else if (WordAt(ps.p, "true") || WordAt(ps.p, "false"))
            {
                type = TOML_BOOL;
                integer = c == 't';
                ps.p += c == 't' ? 4 : 5;
            }
            else if (c == '[')
            {
                result = Fail(&ps, TOML_ERR_UNSUPPORTED, "arrays are not supported");
            }
            else if (c == '{')
            {
                result = Fail(&ps, TOML_ERR_UNSUPPORTED, "inline tables are not supported");
            }
            else if (c == '+' || c == '-' || IsDigit(c) || WordAt(ps.p, "inf") || WordAt(ps.p, "nan"))
            {
                type = TOML_INT;
                result = Integer(&ps, &integer);
            }
            else
            {
                result = Fail(&ps, TOML_ERR_SYNTAX, "expected a value");
            }
            if (result != TOML_OK)
                goto done;

            for (i = 0; i < count && match < 0; i++)
                if (NameIs(keys[i].section, section, sectionLen) && NameIs(keys[i].key, key, keyLen))
                    match = i;
            if (match >= 0)
            {
                unsigned long bit = 1UL << (match % 32);
                unsigned long *seen = match < 32 ? &seenLow : &seenHigh;
                if (*seen & bit)
                {
                    result = Fail(&ps, TOML_ERR_DUPLICATE, "duplicate key");
                    goto done;
                }
                *seen |= bit;
                if (keys[match].type != type)
                {
                    result = Fail(&ps, TOML_ERR_TYPE, keys[match].type == TOML_STRING ? "expected a string"
                                                       : keys[match].type == TOML_BOOL  ? "expected true or false"
                                                                                          : "expected an integer");
                    goto done;
                }
                if (type == TOML_STRING)
                    *(char **)keys[match].dest = string;
                else if (type == TOML_BOOL)
                    *(int *)keys[match].dest = (int)integer;
                else
                    *(long long *)keys[match].dest = integer;
            }
        }
        else if (c == '"' || c == '\'')
        {
            result = Fail(&ps, TOML_ERR_UNSUPPORTED, "quoted keys are not supported");
        }
        else if (c == '=')
        {
            result = Fail(&ps, TOML_ERR_SYNTAX, "missing key before =");
        }
        else if (c != '#' && c != '\n' && c != '\r' && c != '\0')
        {
            result = Fail(&ps, TOML_ERR_SYNTAX, "expected a key or a [section]");
        }
        if (result != TOML_OK || (result = LineEnd(&ps)) != TOML_OK)
            goto done;

        if (*ps.p == '\0')
            break;
        ps.p += *ps.p == '\r' ? 2 : 1;
        ps.line++;
    }

done:
    if (result != TOML_OK && error)
    {
        error->line = ps.line;
        error->message = ps.message;
    }
    return result;
}
