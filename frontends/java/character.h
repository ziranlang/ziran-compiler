#include "../../shared/jvm/character_data.h"
static const char *character_call(Java *j, const char *op, Lexer look) {
  static const char *const names[] = {"isAlphabetic",
                                      "isDefined",
                                      "isDigit",
                                      "isIdentifierIgnorable",
                                      "isIdeographic",
                                      "isJavaIdentifierPart",
                                      "isJavaIdentifierStart",
                                      "isLetter",
                                      "isLetterOrDigit",
                                      "isLowerCase",
                                      "isMirrored",
                                      "isTitleCase",
                                      "isUnicodeIdentifierPart",
                                      "isUnicodeIdentifierStart",
                                      "isUpperCase",
                                      "isEmoji",
                                      "isEmojiComponent",
                                      "isEmojiModifier",
                                      "isEmojiModifierBase",
                                      "isEmojiPresentation",
                                      "isExtendedPictographic",
                                      "getType",
                                      "getDirectionality",
                                      "getNumericValue",
                                      "digit",
                                      "toLowerCase",
                                      "toUpperCase",
                                      "toTitleCase",
                                      NULL};
  if (!strcmp(op, "isJavaLetter"))
    op = "isJavaIdentifierStart";
  if (!strcmp(op, "isJavaLetterOrDigit"))
    op = "isJavaIdentifierPart";
  int code = 0;
  while (names[code] && strcmp(names[code], op))
    code++;
  if (!names[code])
    return NULL;
  while (j->l.token.start < look.token.start)
    next(j);
  j->character_data = 1;
  expect(j, "(");
  write_word(j, format(j, "$javaCharacter(%d,", code));
  const char *type = operation(j, 2);
  if (!strcmp(op, "digit")) {
    expect(j, ",");
    write_word(j, ",");
    expression(j, "int");
  }
  expect(j, ")");
  write_word(j, ")");
  if (!strncmp(op, "is", 2))
    return "boolean";
  if (!strncmp(op, "to", 2) && !strcmp(type, "char"))
    return "char";
  return !strcmp(op, "getDirectionality") ? "byte" : "int";
}
static const char character_support[] =
    "function $charField(pos:number,n:number):number{let v=0;for(let "
    "i=0;i<n;i++){const "
    "c=$charRanges.charCodeAt(pos+i);v=v*16+(c<=57?c-48:c-87);}return v;} "
    "function $javaCharacter(op:number,c:number,radix:number=10):any{ "
    "if(c<0||c>1114111)return op<21?false:op===21?0:op>=25?c:-1; "
    "let lo=0,hi=$charRanges.length/44;while(lo+1<hi){const "
    "mid=(lo+hi)>>>1;if($charField(mid*44,6)<=c)lo=mid;else hi=mid;} "
    "const pos=lo*44;if(op<21)return ($charField(pos+6,6)&(1<<op))!==0; "
    "if(op===21)return $charField(pos+12,2);if(op===22)return "
    "$charField(pos+14,2)-1; "
    "if(op===23)return $charField(pos+16,8)|0;if(op===24){const "
    "d=$charField(pos+24,2)-1;return radix>=2&&radix<=36&&d<radix?d:-1;} "
    "return c+$charField(pos+26+6*(op-25),6)-1114112;} ";
