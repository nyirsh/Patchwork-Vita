/*
 * A small TOML-subset parser for the plugin's config file.
 *
 * It parses a caller-owned, NUL-terminated buffer in place, with no allocation and no C library
 * calls, and fills the destinations a key table names as it reads each line. String values are
 * left in the buffer (NUL-terminated, escapes decoded in place), so the buffer must outlive them.
 *
 * Supported: comments, blank lines, [section], bare keys (A-Z a-z 0-9 _ -) with optional spaces
 * around =, "basic strings" with the TOML escapes, 'literal strings', true/false, and integers
 * (decimal with optional sign and _ separators, 0x, 0o, 0b). LF or CRLF line ends, and a UTF-8
 * byte order mark at the start.
 *
 * Refused with an error, never misread: floats, dates, arrays, inline tables, multi-line strings,
 * dotted or quoted keys, arrays of tables.
 */
#ifndef TOML_H
#define TOML_H

/* The most entries one key table may have: duplicates are tracked in two 32-bit words, so it is fixed */
#define TOML_MAX_KEYS 64

typedef enum
{
    TOML_STRING, /* dest is a char **: set to the value, inside the buffer */
    TOML_BOOL,   /* dest is an int *: set to 1 or 0 */
    TOML_INT     /* dest is a long long * */
} TOMLType;

typedef struct
{
    const char *section; /* without brackets, e.g. "patchwork" */
    const char *key;
    TOMLType type;
    void *dest;
} TOMLKey;

typedef enum
{
    TOML_OK = 0,
    TOML_ERR_ARGS,        /* a NULL buffer, or a bad key table (line is 0) */
    TOML_ERR_SYNTAX,      /* not TOML */
    TOML_ERR_UNSUPPORTED, /* TOML this parser doesn't read: floats, arrays, ... */
    TOML_ERR_NO_SECTION,  /* a key before any [section] */
    TOML_ERR_STRING,      /* an unterminated string, a bad escape or a control character */
    TOML_ERR_DUPLICATE,   /* a key of the table given twice */
    TOML_ERR_TYPE,        /* a key of the table with a value of another type */
    TOML_ERR_RANGE        /* an integer that doesn't fit a long long */
} TOMLResult;

typedef struct
{
    int line;            /* 1-based line of the error, 0 for TOML_ERR_ARGS */
    const char *message; /* a short, static English message: never NULL */
} TOMLError;

/*
 * Parses buf, filling the destinations of the count entries of keys whose section and key it
 * meets (matched exactly, case-sensitively). Keys that aren't in the table are checked, then
 * ignored. Destinations of keys that aren't in the file are left as they were.
 *
 * Returns TOML_OK, or an error, and then fills *error if it isn't NULL. After an error, the
 * destinations of the lines before it may have been filled, and the buffer's text may have been
 * changed: treat the whole config as unreadable.
 *
 * Every write stays between buf and its NUL, for any input.
 */
TOMLResult TOMLParse(char *buf, const TOMLKey *keys, int count, TOMLError *error);

#endif
