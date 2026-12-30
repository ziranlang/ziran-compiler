/* What the processor and the GPU agree on for C tokens: see gpu/c99_tokens.h. This file
 * is read as C99 and as GLSL, so it holds nothing but numbers. */
#ifndef ZIRAN_GPU_C99_LAYOUT
#define ZIRAN_GPU_C99_LAYOUT

/* Bytes that one invocation reads. Each file starts at a chunk. Few bytes keep a GPU
 * busy with short texts and its invocations equally long. */
#define C99_CHUNK 16u
/* A level of a scan joins this many elements into one of the next level. */
#define C99_FAN 256u
#define C99_NO_LEVEL 0xffffffffu

/* Modes: all that the text before a place decides about it without knowing which token
 * is open there. In the first four no token is open, so a chunk may start reading. */
#define MODE_START 0u /* between tokens */
#define MODE_LINE 1u  /* in a comment that ends with its line */
#define MODE_BLOCK 2u /* in the other kind of comment */
#define MODE_STAR 3u  /* the same, after a star */
#define MODE_CODE 4u  /* some token may still be open */
#define MODE_SLASH 5u /* after a slash that may open a comment */
#define MODE_STRING 6u
#define MODE_STRING_ESCAPE 7u /* after a backslash */
#define MODE_CHARACTER 8u
#define MODE_CHARACTER_ESCAPE 9u
#define MODE_FAILED 10u /* a quotation mark without its partner, until the next file */
#define MODES 11u

/* The table of characters: 256 words of these bits. */
#define CHAR_NUMBER 15u   /* its class in a number */
#define CHAR_NAME 16u     /* continues a name */
#define CHAR_DIGIT 32u    /* starts a number */
#define CHAR_SPACE 64u    /* separates tokens */
#define CHAR_ALONE 128u   /* outside quotes and comments no token is open after it */
#define CHAR_ASSIGN 256u  /* one operator together with = */
#define CHAR_DOUBLE 512u  /* one operator together with itself */
#define CHAR_LONGER 1024u /* may start a longer operator */

/* Classes of characters in numbers. */
#define CLASS_OTHER 0u
#define CLASS_DIGIT 1u
#define CLASS_X 2u
#define CLASS_POINT 3u
#define CLASS_E 4u
#define CLASS_P 5u
#define CLASS_HEX 6u /* a to d */
#define CLASS_F 7u
#define CLASS_SUFFIX 8u /* u and l */
#define CLASS_SIGN 9u
#define CLASSES 16u

/* Parts of a number. The table of numbers follows the characters and gives the part
 * after each class of character, or NUMBER_ENDS. */
#define NUMBER_ZERO 0u     /* a first 0 */
#define NUMBER_DECIMAL 1u  /* digits */
#define NUMBER_FRACTION 2u /* after a point */
#define NUMBER_E 3u        /* after e, which a digit follows, perhaps after a sign */
#define NUMBER_EXPONENT 4u
#define NUMBER_HEX 5u /* after 0x */
#define NUMBER_HEX_FRACTION 6u
#define NUMBER_P 7u
#define NUMBER_HEX_EXPONENT 8u
#define NUMBER_SUFFIX 9u
#define NUMBERS 10u
#define NUMBER_ENDS 15u
#define C99_TABLE_WORDS (256u + NUMBERS * CLASSES)

/* Ids of spellings. Punctuation has fixed ids: its character alone, and from here on
 * with an equals sign, doubled, or as listed. Any other token has the number of a token
 * with the same spelling, plus SPELLING_TOKEN. */
#define SPELLING_ASSIGN 256u
#define SPELLING_DOUBLE 384u
#define SPELLING_ARROW 512u
#define SPELLING_CLOSE_BRACE 513u     /* %> */
#define SPELLING_HASH 514u            /* %: */
#define SPELLING_CLOSE_BRACKET 515u   /* :> */
#define SPELLING_OPEN_BRACKET 516u    /* <: */
#define SPELLING_OPEN_BRACE 517u      /* <% */
#define SPELLING_ELLIPSIS 518u
#define SPELLING_HASH_HASH 519u       /* %:%: */
#define SPELLING_SHIFT_LEFT_ASSIGN 520u
#define SPELLING_SHIFT_RIGHT_ASSIGN 521u
#define SPELLING_TOKEN 1024u
#define SPELLING_BITS 24u
#define SPELLING_MASK 0xffffffu

/* A token takes two words: where it starts, and its spelling with the lines since the
 * token before it above SPELLING_BITS. This many means at least so many. */
#define C99_MANY_LINES 255u

/* Words of what a run finds out. The first three are a dispatch over all tokens. */
#define FOUND_GROUPS 0u
#define FOUND_TOKENS 3u
#define FOUND_LINES 4u
#define FOUND_BRACKETS 5u
#define FOUND_WORDS 8u
#define C99_TOKEN_GROUP 256u /* tokens of one workgroup */

/* A bracket without a partner, or another token. */
#define C99_NO_PAIR 0xffffffffu

/* Bit of a token's length while the GPU works: the rest is a spelling. */
#define C99_PUNCTUATION 0x80000000u
#endif
