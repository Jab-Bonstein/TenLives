/* A Bison parser, made by GNU Bison 2.3.  */

/* Skeleton implementation for Bison's Yacc-like parsers in C

   Copyright (C) 1984, 1989, 1990, 2000, 2001, 2002, 2003, 2004, 2005, 2006
   Free Software Foundation, Inc.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2, or (at your option)
   any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.  */

/* As a special exception, you may create a larger work that contains
   part or all of the Bison parser skeleton and distribute that work
   under terms of your choice, so long as that work isn't itself a
   parser generator using the skeleton or a modified version thereof
   as a parser skeleton.  Alternatively, if you modify or redistribute
   the parser skeleton itself, you may (at your option) remove this
   special exception, which will cause the skeleton and the resulting
   Bison output files to be licensed under the GNU General Public
   License without this special exception.

   This special exception was added by the Free Software Foundation in
   version 2.2 of Bison.  */

/* C LALR(1) parser skeleton written by Richard Stallman, by
   simplifying the original so-called "semantic" parser.  */

/* All symbols defined below should begin with yy or YY, to avoid
   infringing on user name space.  This should be done even for local
   variables, as they might otherwise be expanded by user macros.
   There are some unavoidable exceptions within include files to
   define necessary library symbols; they are noted "INFRINGES ON
   USER NAME SPACE" below.  */

/* Identify Bison output.  */
#define YYBISON 1

/* Bison version.  */
#define YYBISON_VERSION "2.3"

/* Skeleton name.  */
#define YYSKELETON_NAME "yacc.c"

/* Pure parsers.  */
#define YYPURE 0

/* Using locations.  */
#define YYLSP_NEEDED 0



/* Tokens.  */
#ifndef YYTOKENTYPE
# define YYTOKENTYPE
   /* Put the tokens into the symbol table, so that GDB and other debuggers
      know about them.  */
   enum yytokentype {
     sySkip = 258,
     syRoutine = 259,
     sySimpleRoutine = 260,
     sySubsystem = 261,
     syKernelUser = 262,
     syKernelServer = 263,
     syMsgOption = 264,
     syMsgSeqno = 265,
     syWaitTime = 266,
     sySendTime = 267,
     syNoWaitTime = 268,
     syErrorProc = 269,
     syServerPrefix = 270,
     syUserPrefix = 271,
     syServerDemux = 272,
     syRCSId = 273,
     syImport = 274,
     syUImport = 275,
     sySImport = 276,
     syIImport = 277,
     syDImport = 278,
     syIn = 279,
     syOut = 280,
     syInOut = 281,
     syUserImpl = 282,
     syServerImpl = 283,
     syRequestPort = 284,
     syReplyPort = 285,
     sySReplyPort = 286,
     syUReplyPort = 287,
     syType = 288,
     syArray = 289,
     syStruct = 290,
     syOf = 291,
     syInTran = 292,
     syOutTran = 293,
     syDestructor = 294,
     syCType = 295,
     syCUserType = 296,
     syUserTypeLimit = 297,
     syOnStackLimit = 298,
     syCServerType = 299,
     syPointerTo = 300,
     syPointerToIfNot = 301,
     syValueOf = 302,
     syCString = 303,
     syUserSecToken = 304,
     syServerSecToken = 305,
     syColon = 306,
     sySemi = 307,
     syComma = 308,
     syPlus = 309,
     syMinus = 310,
     syStar = 311,
     syDiv = 312,
     syLParen = 313,
     syRParen = 314,
     syEqual = 315,
     syCaret = 316,
     syTilde = 317,
     syLAngle = 318,
     syRAngle = 319,
     syLBrack = 320,
     syRBrack = 321,
     syBar = 322,
     syError = 323,
     syNumber = 324,
     sySymbolicType = 325,
     syIdentifier = 326,
     syString = 327,
     syQString = 328,
     syFileName = 329,
     syIPCFlag = 330
   };
#endif
/* Tokens.  */
#define sySkip 258
#define syRoutine 259
#define sySimpleRoutine 260
#define sySubsystem 261
#define syKernelUser 262
#define syKernelServer 263
#define syMsgOption 264
#define syMsgSeqno 265
#define syWaitTime 266
#define sySendTime 267
#define syNoWaitTime 268
#define syErrorProc 269
#define syServerPrefix 270
#define syUserPrefix 271
#define syServerDemux 272
#define syRCSId 273
#define syImport 274
#define syUImport 275
#define sySImport 276
#define syIImport 277
#define syDImport 278
#define syIn 279
#define syOut 280
#define syInOut 281
#define syUserImpl 282
#define syServerImpl 283
#define syRequestPort 284
#define syReplyPort 285
#define sySReplyPort 286
#define syUReplyPort 287
#define syType 288
#define syArray 289
#define syStruct 290
#define syOf 291
#define syInTran 292
#define syOutTran 293
#define syDestructor 294
#define syCType 295
#define syCUserType 296
#define syUserTypeLimit 297
#define syOnStackLimit 298
#define syCServerType 299
#define syPointerTo 300
#define syPointerToIfNot 301
#define syValueOf 302
#define syCString 303
#define syUserSecToken 304
#define syServerSecToken 305
#define syColon 306
#define sySemi 307
#define syComma 308
#define syPlus 309
#define syMinus 310
#define syStar 311
#define syDiv 312
#define syLParen 313
#define syRParen 314
#define syEqual 315
#define syCaret 316
#define syTilde 317
#define syLAngle 318
#define syRAngle 319
#define syLBrack 320
#define syRBrack 321
#define syBar 322
#define syError 323
#define syNumber 324
#define sySymbolicType 325
#define syIdentifier 326
#define syString 327
#define syQString 328
#define syFileName 329
#define syIPCFlag 330




/* Copy the first part of user declarations.  */
#line 149 "parser.y"


#include "lexxer.h"
#include "strdefs.h"
#include "type.h"
#include "routine.h"
#include "statement.h"
#include "global.h"
#include "error.h"

static char *import_name();



/* Enabling traces.  */
#ifndef YYDEBUG
# define YYDEBUG 0
#endif

/* Enabling verbose error messages.  */
#ifdef YYERROR_VERBOSE
# undef YYERROR_VERBOSE
# define YYERROR_VERBOSE 1
#else
# define YYERROR_VERBOSE 0
#endif

/* Enabling the token table.  */
#ifndef YYTOKEN_TABLE
# define YYTOKEN_TABLE 0
#endif

#if ! defined YYSTYPE && ! defined YYSTYPE_IS_DECLARED
typedef union YYSTYPE
#line 164 "parser.y"
{
    u_int number;
    identifier_t identifier;
    string_t string;
    statement_kind_t statement_kind;
    ipc_type_t *type;
    struct
    {
	u_int innumber;		/* msgt_name value, when sending */
	string_t instr;
	u_int outnumber;	/* msgt_name value, when receiving */
	string_t outstr;
	u_int size;		/* 0 means there is no default size */
    } symtype;
    routine_t *routine;
    arg_kind_t direction;
    argument_t *argument;
    ipc_flags_t flag;
}
/* Line 193 of yacc.c.  */
#line 280 "../../../hosttools/obj/migcom26/parser.c"
	YYSTYPE;
# define yystype YYSTYPE /* obsolescent; will be withdrawn */
# define YYSTYPE_IS_DECLARED 1
# define YYSTYPE_IS_TRIVIAL 1
#endif



/* Copy the second part of user declarations.  */


/* Line 216 of yacc.c.  */
#line 293 "../../../hosttools/obj/migcom26/parser.c"

#ifdef short
# undef short
#endif

#ifdef YYTYPE_UINT8
typedef YYTYPE_UINT8 yytype_uint8;
#else
typedef unsigned char yytype_uint8;
#endif

#ifdef YYTYPE_INT8
typedef YYTYPE_INT8 yytype_int8;
#elif (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
typedef signed char yytype_int8;
#else
typedef short int yytype_int8;
#endif

#ifdef YYTYPE_UINT16
typedef YYTYPE_UINT16 yytype_uint16;
#else
typedef unsigned short int yytype_uint16;
#endif

#ifdef YYTYPE_INT16
typedef YYTYPE_INT16 yytype_int16;
#else
typedef short int yytype_int16;
#endif

#ifndef YYSIZE_T
# ifdef __SIZE_TYPE__
#  define YYSIZE_T __SIZE_TYPE__
# elif defined size_t
#  define YYSIZE_T size_t
# elif ! defined YYSIZE_T && (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
#  include <stddef.h> /* INFRINGES ON USER NAME SPACE */
#  define YYSIZE_T size_t
# else
#  define YYSIZE_T unsigned int
# endif
#endif

#define YYSIZE_MAXIMUM ((YYSIZE_T) -1)

#ifndef YY_
# if defined YYENABLE_NLS && YYENABLE_NLS
#  if ENABLE_NLS
#   include <libintl.h> /* INFRINGES ON USER NAME SPACE */
#   define YY_(msgid) dgettext ("bison-runtime", msgid)
#  endif
# endif
# ifndef YY_
#  define YY_(msgid) msgid
# endif
#endif

/* Suppress unused-variable warnings by "using" E.  */
#if ! defined lint || defined __GNUC__
# define YYUSE(e) ((void) (e))
#else
# define YYUSE(e) /* empty */
#endif

/* Identity function, used to suppress warnings about constant conditions.  */
#ifndef lint
# define YYID(n) (n)
#else
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static int
YYID (int i)
#else
static int
YYID (i)
    int i;
#endif
{
  return i;
}
#endif

#if ! defined yyoverflow || YYERROR_VERBOSE

/* The parser invokes alloca or malloc; define the necessary symbols.  */

# ifdef YYSTACK_USE_ALLOCA
#  if YYSTACK_USE_ALLOCA
#   ifdef __GNUC__
#    define YYSTACK_ALLOC __builtin_alloca
#   elif defined __BUILTIN_VA_ARG_INCR
#    include <alloca.h> /* INFRINGES ON USER NAME SPACE */
#   elif defined _AIX
#    define YYSTACK_ALLOC __alloca
#   elif defined _MSC_VER
#    include <malloc.h> /* INFRINGES ON USER NAME SPACE */
#    define alloca _alloca
#   else
#    define YYSTACK_ALLOC alloca
#    if ! defined _ALLOCA_H && ! defined _STDLIB_H && (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
#     include <stdlib.h> /* INFRINGES ON USER NAME SPACE */
#     ifndef _STDLIB_H
#      define _STDLIB_H 1
#     endif
#    endif
#   endif
#  endif
# endif

# ifdef YYSTACK_ALLOC
   /* Pacify GCC's `empty if-body' warning.  */
#  define YYSTACK_FREE(Ptr) do { /* empty */; } while (YYID (0))
#  ifndef YYSTACK_ALLOC_MAXIMUM
    /* The OS might guarantee only one guard page at the bottom of the stack,
       and a page size can be as small as 4096 bytes.  So we cannot safely
       invoke alloca (N) if N exceeds 4096.  Use a slightly smaller number
       to allow for a few compiler-allocated temporary stack slots.  */
#   define YYSTACK_ALLOC_MAXIMUM 4032 /* reasonable circa 2006 */
#  endif
# else
#  define YYSTACK_ALLOC YYMALLOC
#  define YYSTACK_FREE YYFREE
#  ifndef YYSTACK_ALLOC_MAXIMUM
#   define YYSTACK_ALLOC_MAXIMUM YYSIZE_MAXIMUM
#  endif
#  if (defined __cplusplus && ! defined _STDLIB_H \
       && ! ((defined YYMALLOC || defined malloc) \
	     && (defined YYFREE || defined free)))
#   include <stdlib.h> /* INFRINGES ON USER NAME SPACE */
#   ifndef _STDLIB_H
#    define _STDLIB_H 1
#   endif
#  endif
#  ifndef YYMALLOC
#   define YYMALLOC malloc
#   if ! defined malloc && ! defined _STDLIB_H && (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
void *malloc (YYSIZE_T); /* INFRINGES ON USER NAME SPACE */
#   endif
#  endif
#  ifndef YYFREE
#   define YYFREE free
#   if ! defined free && ! defined _STDLIB_H && (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
void free (void *); /* INFRINGES ON USER NAME SPACE */
#   endif
#  endif
# endif
#endif /* ! defined yyoverflow || YYERROR_VERBOSE */


#if (! defined yyoverflow \
     && (! defined __cplusplus \
	 || (defined YYSTYPE_IS_TRIVIAL && YYSTYPE_IS_TRIVIAL)))

/* A type that is properly aligned for any stack member.  */
union yyalloc
{
  yytype_int16 yyss;
  YYSTYPE yyvs;
  };

/* The size of the maximum gap between one aligned stack and the next.  */
# define YYSTACK_GAP_MAXIMUM (sizeof (union yyalloc) - 1)

/* The size of an array large to enough to hold all stacks, each with
   N elements.  */
# define YYSTACK_BYTES(N) \
     ((N) * (sizeof (yytype_int16) + sizeof (YYSTYPE)) \
      + YYSTACK_GAP_MAXIMUM)

/* Copy COUNT objects from FROM to TO.  The source and destination do
   not overlap.  */
# ifndef YYCOPY
#  if defined __GNUC__ && 1 < __GNUC__
#   define YYCOPY(To, From, Count) \
      __builtin_memcpy (To, From, (Count) * sizeof (*(From)))
#  else
#   define YYCOPY(To, From, Count)		\
      do					\
	{					\
	  YYSIZE_T yyi;				\
	  for (yyi = 0; yyi < (Count); yyi++)	\
	    (To)[yyi] = (From)[yyi];		\
	}					\
      while (YYID (0))
#  endif
# endif

/* Relocate STACK from its old location to the new one.  The
   local variables YYSIZE and YYSTACKSIZE give the old and new number of
   elements in the stack, and YYPTR gives the new location of the
   stack.  Advance YYPTR to a properly aligned location for the next
   stack.  */
# define YYSTACK_RELOCATE(Stack)					\
    do									\
      {									\
	YYSIZE_T yynewbytes;						\
	YYCOPY (&yyptr->Stack, Stack, yysize);				\
	Stack = &yyptr->Stack;						\
	yynewbytes = yystacksize * sizeof (*Stack) + YYSTACK_GAP_MAXIMUM; \
	yyptr += yynewbytes / sizeof (*yyptr);				\
      }									\
    while (YYID (0))

#endif

/* YYFINAL -- State number of the termination state.  */
#define YYFINAL  2
/* YYLAST -- Last index in YYTABLE.  */
#define YYLAST   255

/* YYNTOKENS -- Number of terminals.  */
#define YYNTOKENS  76
/* YYNNTS -- Number of nonterminals.  */
#define YYNNTS  50
/* YYNRULES -- Number of rules.  */
#define YYNRULES  123
/* YYNRULES -- Number of states.  */
#define YYNSTATES  242

/* YYTRANSLATE(YYLEX) -- Bison symbol number corresponding to YYLEX.  */
#define YYUNDEFTOK  2
#define YYMAXUTOK   330

#define YYTRANSLATE(YYX)						\
  ((unsigned int) (YYX) <= YYMAXUTOK ? yytranslate[YYX] : YYUNDEFTOK)

/* YYTRANSLATE[YYLEX] -- Bison symbol number corresponding to YYLEX.  */
static const yytype_uint8 yytranslate[] =
{
       0,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     1,     2,     3,     4,
       5,     6,     7,     8,     9,    10,    11,    12,    13,    14,
      15,    16,    17,    18,    19,    20,    21,    22,    23,    24,
      25,    26,    27,    28,    29,    30,    31,    32,    33,    34,
      35,    36,    37,    38,    39,    40,    41,    42,    43,    44,
      45,    46,    47,    48,    49,    50,    51,    52,    53,    54,
      55,    56,    57,    58,    59,    60,    61,    62,    63,    64,
      65,    66,    67,    68,    69,    70,    71,    72,    73,    74,
      75
};

#if YYDEBUG
/* YYPRHS[YYN] -- Index of the first RHS symbol of rule number YYN in
   YYRHS.  */
static const yytype_uint16 yyprhs[] =
{
       0,     0,     3,     4,     7,    10,    13,    16,    19,    22,
      25,    28,    31,    34,    37,    40,    43,    46,    49,    51,
      54,    59,    61,    62,    65,    67,    69,    71,    73,    77,
      80,    83,    87,    89,    92,    95,    98,   101,   105,   107,
     109,   111,   113,   115,   119,   122,   126,   128,   137,   146,
     154,   159,   164,   169,   171,   173,   176,   179,   182,   185,
     187,   189,   194,   201,   206,   208,   215,   217,   219,   221,
     225,   227,   232,   238,   246,   252,   258,   263,   270,   272,
     275,   279,   283,   287,   291,   293,   297,   299,   301,   305,
     309,   312,   316,   318,   320,   324,   328,   333,   337,   343,
     344,   346,   348,   350,   352,   354,   356,   358,   360,   362,
     364,   366,   368,   370,   372,   374,   377,   380,   383,   384,
     388,   394,   395,   396
};

/* YYRHS -- A `-1'-separated list of the rules' RHS.  */
static const yytype_int8 yyrhs[] =
{
      77,     0,    -1,    -1,    77,    78,    -1,    79,    52,    -1,
      88,    52,    -1,    85,    52,    -1,    86,    52,    -1,    87,
      52,    -1,    89,    52,    -1,    90,    52,    -1,    91,    52,
      -1,    92,    52,    -1,    96,    52,    -1,   111,    52,    -1,
       3,    52,    -1,    93,    52,    -1,    95,    52,    -1,    52,
      -1,     1,    52,    -1,    80,    81,    83,    84,    -1,     6,
      -1,    -1,    81,    82,    -1,     7,    -1,     8,    -1,    71,
      -1,    69,    -1,   123,     9,    72,    -1,    42,    69,    -1,
      43,    69,    -1,   123,    11,    72,    -1,    13,    -1,    14,
      71,    -1,    15,    71,    -1,    16,    71,    -1,    17,    71,
      -1,   124,    94,    74,    -1,    19,    -1,    20,    -1,    21,
      -1,    22,    -1,    23,    -1,   125,    18,    73,    -1,    33,
      97,    -1,    71,    60,    98,    -1,    99,    -1,    98,    37,
      51,    71,    71,    58,    71,    59,    -1,    98,    38,    51,
      71,    71,    58,    71,    59,    -1,    98,    39,    51,    71,
      58,    71,    59,    -1,    98,    40,    51,    71,    -1,    98,
      41,    51,    71,    -1,    98,    44,    51,    71,    -1,   101,
      -1,   104,    -1,   105,    99,    -1,   106,    99,    -1,    61,
      99,    -1,   107,    99,    -1,   108,    -1,   100,    -1,    45,
      58,   109,    59,    -1,    46,    58,   109,    53,   109,    59,
      -1,    47,    58,   109,    59,    -1,   103,    -1,    58,   103,
      53,   110,   122,    59,    -1,    69,    -1,    70,    -1,   102,
      -1,   102,    67,   102,    -1,    71,    -1,    34,    65,    66,
      36,    -1,    34,    65,    56,    66,    36,    -1,    34,    65,
      56,    51,   110,    66,    36,    -1,    34,    65,   110,    66,
      36,    -1,    35,    65,   110,    66,    36,    -1,    48,    65,
     110,    66,    -1,    48,    65,    56,    51,   110,    66,    -1,
      71,    -1,   109,    71,    -1,   110,    54,   110,    -1,   110,
      55,   110,    -1,   110,    56,   110,    -1,   110,    57,   110,
      -1,    69,    -1,    58,   110,    59,    -1,   112,    -1,   113,
      -1,     4,    71,   114,    -1,     5,    71,   114,    -1,    58,
      59,    -1,    58,   115,    59,    -1,   116,    -1,   117,    -1,
     116,    52,   115,    -1,   117,    52,   115,    -1,   118,    71,
     121,   122,    -1,   120,    71,   121,    -1,   119,    71,   121,
      53,    71,    -1,    -1,    24,    -1,    25,    -1,    26,    -1,
      29,    -1,    30,    -1,    31,    -1,    32,    -1,    11,    -1,
      12,    -1,     9,    -1,    28,    -1,    27,    -1,    50,    -1,
      49,    -1,    10,    -1,    51,    71,    -1,    51,    97,    -1,
      51,   100,    -1,    -1,   122,    53,    75,    -1,   122,    53,
      75,    65,    66,    -1,    -1,    -1,    -1
};

/* YYRLINE[YYN] -- source line where rule number YYN was defined.  */
static const yytype_uint16 yyrline[] =
{
       0,   186,   186,   187,   190,   191,   192,   193,   194,   195,
     196,   197,   198,   199,   200,   210,   212,   213,   214,   215,
     219,   232,   244,   245,   248,   259,   267,   270,   273,   290,
     293,   297,   303,   311,   319,   327,   335,   343,   354,   355,
     356,   357,   358,   361,   371,   381,   385,   387,   407,   427,
     442,   456,   465,   477,   479,   481,   483,   485,   487,   489,
     491,   495,   497,   500,   504,   510,   517,   523,   527,   529,
     553,   557,   559,   561,   566,   570,   574,   576,   581,   583,
     587,   589,   591,   593,   595,   597,   602,   603,   606,   610,
     614,   616,   621,   623,   625,   630,   637,   658,   665,   676,
     677,   678,   679,   680,   681,   682,   683,   684,   685,   686,
     689,   690,   693,   694,   695,   698,   704,   706,   711,   712,
     719,   728,   732,   736
};
#endif

#if YYDEBUG || YYERROR_VERBOSE || YYTOKEN_TABLE
/* YYTNAME[SYMBOL-NUM] -- String name of the symbol SYMBOL-NUM.
   First, the terminals, then, starting at YYNTOKENS, nonterminals.  */
static const char *const yytname[] =
{
  "$end", "error", "$undefined", "sySkip", "syRoutine", "sySimpleRoutine",
  "sySubsystem", "syKernelUser", "syKernelServer", "syMsgOption",
  "syMsgSeqno", "syWaitTime", "sySendTime", "syNoWaitTime", "syErrorProc",
  "syServerPrefix", "syUserPrefix", "syServerDemux", "syRCSId", "syImport",
  "syUImport", "sySImport", "syIImport", "syDImport", "syIn", "syOut",
  "syInOut", "syUserImpl", "syServerImpl", "syRequestPort", "syReplyPort",
  "sySReplyPort", "syUReplyPort", "syType", "syArray", "syStruct", "syOf",
  "syInTran", "syOutTran", "syDestructor", "syCType", "syCUserType",
  "syUserTypeLimit", "syOnStackLimit", "syCServerType", "syPointerTo",
  "syPointerToIfNot", "syValueOf", "syCString", "syUserSecToken",
  "syServerSecToken", "syColon", "sySemi", "syComma", "syPlus", "syMinus",
  "syStar", "syDiv", "syLParen", "syRParen", "syEqual", "syCaret",
  "syTilde", "syLAngle", "syRAngle", "syLBrack", "syRBrack", "syBar",
  "syError", "syNumber", "sySymbolicType", "syIdentifier", "syString",
  "syQString", "syFileName", "syIPCFlag", "$accept", "Statements",
  "Statement", "Subsystem", "SubsystemStart", "SubsystemMods",
  "SubsystemMod", "SubsystemName", "SubsystemBase", "MsgOption",
  "UserTypeLimit", "OnStackLimit", "WaitTime", "Error", "ServerPrefix",
  "UserPrefix", "ServerDemux", "Import", "ImportIndicant", "RCSDecl",
  "TypeDecl", "NamedTypeSpec", "TransTypeSpec", "TypeSpec",
  "NativeTypeSpec", "BasicTypeSpec", "PrimIPCType", "IPCType",
  "PrevTypeSpec", "VarArrayHead", "ArrayHead", "StructHead", "CStringSpec",
  "TypePhrase", "IntExp", "RoutineDecl", "Routine", "SimpleRoutine",
  "Arguments", "ArgumentList", "Argument", "Trailer", "Direction",
  "TrImplKeyword", "TrExplKeyword", "ArgumentType", "IPCFlags",
  "LookString", "LookFileName", "LookQString", 0
};
#endif

# ifdef YYPRINT
/* YYTOKNUM[YYLEX-NUM] -- Internal token number corresponding to
   token YYLEX-NUM.  */
static const yytype_uint16 yytoknum[] =
{
       0,   256,   257,   258,   259,   260,   261,   262,   263,   264,
     265,   266,   267,   268,   269,   270,   271,   272,   273,   274,
     275,   276,   277,   278,   279,   280,   281,   282,   283,   284,
     285,   286,   287,   288,   289,   290,   291,   292,   293,   294,
     295,   296,   297,   298,   299,   300,   301,   302,   303,   304,
     305,   306,   307,   308,   309,   310,   311,   312,   313,   314,
     315,   316,   317,   318,   319,   320,   321,   322,   323,   324,
     325,   326,   327,   328,   329,   330
};
# endif

/* YYR1[YYN] -- Symbol number of symbol that rule YYN derives.  */
static const yytype_uint8 yyr1[] =
{
       0,    76,    77,    77,    78,    78,    78,    78,    78,    78,
      78,    78,    78,    78,    78,    78,    78,    78,    78,    78,
      79,    80,    81,    81,    82,    82,    83,    84,    85,    86,
      87,    88,    88,    89,    90,    91,    92,    93,    94,    94,
      94,    94,    94,    95,    96,    97,    98,    98,    98,    98,
      98,    98,    98,    99,    99,    99,    99,    99,    99,    99,
      99,   100,   100,   100,   101,   101,   102,   102,   103,   103,
     104,   105,   105,   105,   106,   107,   108,   108,   109,   109,
     110,   110,   110,   110,   110,   110,   111,   111,   112,   113,
     114,   114,   115,   115,   115,   115,   116,   117,   117,   118,
     118,   118,   118,   118,   118,   118,   118,   118,   118,   118,
     119,   119,   120,   120,   120,   121,   121,   121,   122,   122,
     122,   123,   124,   125
};

/* YYR2[YYN] -- Number of symbols composing right hand side of rule YYN.  */
static const yytype_uint8 yyr2[] =
{
       0,     2,     0,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     1,     2,
       4,     1,     0,     2,     1,     1,     1,     1,     3,     2,
       2,     3,     1,     2,     2,     2,     2,     3,     1,     1,
       1,     1,     1,     3,     2,     3,     1,     8,     8,     7,
       4,     4,     4,     1,     1,     2,     2,     2,     2,     1,
       1,     4,     6,     4,     1,     6,     1,     1,     1,     3,
       1,     4,     5,     7,     5,     5,     4,     6,     1,     2,
       3,     3,     3,     3,     1,     3,     1,     1,     3,     3,
       2,     3,     1,     1,     3,     3,     4,     3,     5,     0,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     2,     2,     2,     0,     3,
       5,     0,     0,     0
};

/* YYDEFACT[STATE-NAME] -- Default rule to reduce with in state
   STATE-NUM when YYTABLE doesn't specify something else to do.  Zero
   means the default is an error.  */
static const yytype_uint8 yydefact[] =
{
       2,     0,     1,     0,     0,     0,     0,    21,    32,     0,
       0,     0,     0,     0,     0,     0,    18,     3,     0,    22,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,    86,    87,     0,     0,     0,    19,    15,     0,
       0,    33,    34,    35,    36,     0,    44,    29,    30,     4,
       0,     6,     7,     8,     5,     9,    10,    11,    12,    16,
      17,    13,    14,     0,     0,    38,    39,    40,    41,    42,
       0,     0,    99,    88,    89,     0,    24,    25,    26,    23,
       0,    28,    31,    37,    43,   109,   114,   107,   108,   100,
     101,   102,   111,   110,   103,   104,   105,   106,   113,   112,
      90,     0,    92,    93,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,    66,    67,    70,    45,    46,
      60,    53,    68,    64,    54,     0,     0,     0,    59,    27,
      20,    91,    99,    99,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,    57,     0,     0,     0,     0,     0,
       0,     0,    55,    56,    58,    94,    95,     0,   118,     0,
      97,     0,     0,     0,    84,     0,     0,    78,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
      69,   115,   116,   117,    96,     0,     0,     0,     0,    71,
       0,     0,     0,     0,     0,     0,    61,    79,     0,    63,
       0,    76,   118,     0,     0,     0,    50,    51,    52,     0,
      98,     0,    72,    85,    80,    81,    82,    83,    74,    75,
       0,     0,     0,     0,     0,     0,   119,     0,    62,    77,
      65,     0,     0,     0,     0,    73,     0,     0,    49,   120,
      47,    48
};

/* YYDEFGOTO[NTERM-NUM].  */
static const yytype_int16 yydefgoto[] =
{
      -1,     1,    17,    18,    19,    50,    79,    80,   130,    20,
      21,    22,    23,    24,    25,    26,    27,    28,    70,    29,
      30,    46,   118,   119,   120,   121,   122,   123,   124,   125,
     126,   127,   128,   168,   165,    31,    32,    33,    73,   101,
     102,   103,   104,   105,   106,   158,   184,    34,    35,    36
};

/* YYPACT[STATE-NUM] -- Index in YYTABLE of the portion describing
   STATE-NUM.  */
#define YYPACT_NINF -137
static const yytype_int16 yypact[] =
{
    -137,    66,  -137,   -43,   -40,   -31,   -29,  -137,  -137,   -22,
     -11,     5,     7,    30,    34,    42,  -137,  -137,    61,  -137,
      64,    65,    78,    98,    99,   101,   108,   109,   110,   114,
     126,   127,  -137,  -137,    -1,   169,   149,  -137,  -137,    88,
      88,  -137,  -137,  -137,  -137,   133,  -137,  -137,  -137,  -137,
      -7,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,
    -137,  -137,  -137,    82,   122,  -137,  -137,  -137,  -137,  -137,
     112,   123,     4,  -137,  -137,    94,  -137,  -137,  -137,  -137,
     129,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,
    -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,
    -137,   138,   143,   147,   130,   131,   132,   135,   139,   148,
     150,   151,   140,   -44,    94,  -137,  -137,  -137,   136,  -137,
    -137,  -137,   144,  -137,  -137,    94,    94,    94,  -137,  -137,
    -137,  -137,    95,    95,   156,   156,   156,   -19,   -17,   141,
     141,   141,   -10,   157,  -137,   162,   163,   164,   165,   166,
     167,   -44,  -137,  -137,  -137,  -137,  -137,   -28,  -137,   168,
    -137,   -45,   -17,   183,  -137,    36,    77,  -137,     2,   -51,
      39,   171,    81,   -17,   152,   153,   154,   155,   158,   159,
    -137,   133,  -137,  -137,   174,   160,   -17,   184,   128,  -137,
     -17,   -17,   -17,   -17,   192,   196,  -137,  -137,   141,  -137,
     -17,  -137,    40,   170,   172,   175,  -137,  -137,  -137,   161,
    -137,   102,  -137,  -137,   -12,   -12,  -137,  -137,  -137,  -137,
      41,   115,    15,   176,   177,   173,   180,   201,  -137,  -137,
    -137,   178,   179,   181,   182,  -137,   187,   188,  -137,  -137,
    -137,  -137
};

/* YYPGOTO[NTERM-NUM].  */
static const yytype_int16 yypgoto[] =
{
    -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,
    -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,  -137,
    -137,    85,  -137,  -103,    96,  -137,    87,   142,  -137,  -137,
    -137,  -137,  -137,  -136,  -135,  -137,  -137,  -137,   199,   -18,
    -137,  -137,  -137,  -137,  -137,    13,    49,  -137,  -137,  -137
};

/* YYTABLE[YYPACT[STATE-NUM]].  What to do in state STATE-NUM.  If
   positive, shift that token.  If negative, reduce the rule which
   number is the opposite.  If zero, do what YYDEFACT says.
   If YYTABLE_NINF, syntax error.  */
#define YYTABLE_NINF -124
static const yytype_int16 yytable[] =
{
      76,    77,   198,   166,   169,   170,   186,   172,    63,    37,
      64,   144,    38,    85,    86,    87,    88,   109,   110,   111,
     197,   187,   152,   153,   154,   115,   116,   188,    89,    90,
      91,    92,    93,    94,    95,    96,    97,   161,   202,   162,
      39,   162,    40,   181,   192,   193,   171,   163,   162,    41,
     164,   211,   164,    98,    99,   214,   215,   216,   217,   164,
      42,   196,   220,   100,    78,   221,     2,     3,   209,     4,
       5,     6,     7,   197,   230,  -121,    43,  -121,    44,     8,
       9,    10,    11,    12,  -123,  -122,  -122,  -122,  -122,  -122,
     190,   191,   192,   193,   190,   191,   192,   193,   199,    13,
     228,    45,   194,    47,    85,    86,    87,    88,    14,    15,
     197,    48,   197,    49,   155,   156,    51,    52,    16,    89,
      90,    91,    92,    93,    94,    95,    96,    97,   107,   108,
      53,   190,   191,   192,   193,   190,   191,   192,   193,   109,
     110,   111,   112,   195,    98,    99,    72,   201,   159,   160,
      54,    55,   113,    56,    81,   114,   190,   191,   192,   193,
      57,    58,    59,   115,   116,   117,    60,    71,   227,   190,
     191,   192,   193,   145,   146,   147,   148,   149,    61,    62,
     150,   229,   190,   191,   192,   193,    83,   213,    65,    66,
      67,    68,    69,    75,    82,   132,    84,   131,   129,   133,
     137,   134,   135,   136,   138,   142,   139,   157,   140,   141,
     173,   151,   167,   174,   175,   176,   177,   178,   179,   189,
     212,   185,   200,   203,   204,   205,   206,   209,   218,   207,
     208,   210,   219,   225,   231,   232,   226,   235,   180,    74,
     238,   223,   182,   224,   233,   234,   240,   241,   239,   236,
     237,   222,     0,   183,     0,   143
};

static const yytype_int16 yycheck[] =
{
       7,     8,    53,   138,   140,   141,    51,   142,     9,    52,
      11,   114,    52,     9,    10,    11,    12,    45,    46,    47,
      71,    66,   125,   126,   127,    69,    70,   162,    24,    25,
      26,    27,    28,    29,    30,    31,    32,    56,   173,    58,
      71,    58,    71,    71,    56,    57,    56,    66,    58,    71,
      69,   186,    69,    49,    50,   190,   191,   192,   193,    69,
      71,    59,   198,    59,    71,   200,     0,     1,    53,     3,
       4,     5,     6,    71,    59,     9,    71,    11,    71,    13,
      14,    15,    16,    17,    18,    19,    20,    21,    22,    23,
      54,    55,    56,    57,    54,    55,    56,    57,    59,    33,
      59,    71,    66,    69,     9,    10,    11,    12,    42,    43,
      71,    69,    71,    52,   132,   133,    52,    52,    52,    24,
      25,    26,    27,    28,    29,    30,    31,    32,    34,    35,
      52,    54,    55,    56,    57,    54,    55,    56,    57,    45,
      46,    47,    48,    66,    49,    50,    58,    66,   135,   136,
      52,    52,    58,    52,    72,    61,    54,    55,    56,    57,
      52,    52,    52,    69,    70,    71,    52,    18,    66,    54,
      55,    56,    57,    37,    38,    39,    40,    41,    52,    52,
      44,    66,    54,    55,    56,    57,    74,    59,    19,    20,
      21,    22,    23,    60,    72,    52,    73,    59,    69,    52,
      65,    71,    71,    71,    65,    65,    58,    51,    58,    58,
      53,    67,    71,    51,    51,    51,    51,    51,    51,    36,
      36,    53,    51,    71,    71,    71,    71,    53,    36,    71,
      71,    71,    36,    58,    58,    58,    75,    36,   151,    40,
      59,    71,   157,    71,    71,    65,    59,    59,    66,    71,
      71,   202,    -1,   157,    -1,   113
};

/* YYSTOS[STATE-NUM] -- The (internal number of the) accessing
   symbol of state STATE-NUM.  */
static const yytype_uint8 yystos[] =
{
       0,    77,     0,     1,     3,     4,     5,     6,    13,    14,
      15,    16,    17,    33,    42,    43,    52,    78,    79,    80,
      85,    86,    87,    88,    89,    90,    91,    92,    93,    95,
      96,   111,   112,   113,   123,   124,   125,    52,    52,    71,
      71,    71,    71,    71,    71,    71,    97,    69,    69,    52,
      81,    52,    52,    52,    52,    52,    52,    52,    52,    52,
      52,    52,    52,     9,    11,    19,    20,    21,    22,    23,
      94,    18,    58,   114,   114,    60,     7,     8,    71,    82,
      83,    72,    72,    74,    73,     9,    10,    11,    12,    24,
      25,    26,    27,    28,    29,    30,    31,    32,    49,    50,
      59,   115,   116,   117,   118,   119,   120,    34,    35,    45,
      46,    47,    48,    58,    61,    69,    70,    71,    98,    99,
     100,   101,   102,   103,   104,   105,   106,   107,   108,    69,
      84,    59,    52,    52,    71,    71,    71,    65,    65,    58,
      58,    58,    65,   103,    99,    37,    38,    39,    40,    41,
      44,    67,    99,    99,    99,   115,   115,    51,   121,   121,
     121,    56,    58,    66,    69,   110,   110,    71,   109,   109,
     109,    56,   110,    53,    51,    51,    51,    51,    51,    51,
     102,    71,    97,   100,   122,    53,    51,    66,   110,    36,
      54,    55,    56,    57,    66,    66,    59,    71,    53,    59,
      51,    66,   110,    71,    71,    71,    71,    71,    71,    53,
      71,   110,    36,    59,   110,   110,   110,   110,    36,    36,
     109,   110,   122,    71,    71,    58,    75,    66,    59,    66,
      59,    58,    58,    71,    65,    36,    71,    71,    59,    66,
      59,    59
};

#define yyerrok		(yyerrstatus = 0)
#define yyclearin	(yychar = YYEMPTY)
#define YYEMPTY		(-2)
#define YYEOF		0

#define YYACCEPT	goto yyacceptlab
#define YYABORT		goto yyabortlab
#define YYERROR		goto yyerrorlab


/* Like YYERROR except do call yyerror.  This remains here temporarily
   to ease the transition to the new meaning of YYERROR, for GCC.
   Once GCC version 2 has supplanted version 1, this can go.  */

#define YYFAIL		goto yyerrlab

#define YYRECOVERING()  (!!yyerrstatus)

#define YYBACKUP(Token, Value)					\
do								\
  if (yychar == YYEMPTY && yylen == 1)				\
    {								\
      yychar = (Token);						\
      yylval = (Value);						\
      yytoken = YYTRANSLATE (yychar);				\
      YYPOPSTACK (1);						\
      goto yybackup;						\
    }								\
  else								\
    {								\
      yyerror (YY_("syntax error: cannot back up")); \
      YYERROR;							\
    }								\
while (YYID (0))


#define YYTERROR	1
#define YYERRCODE	256


/* YYLLOC_DEFAULT -- Set CURRENT to span from RHS[1] to RHS[N].
   If N is 0, then set CURRENT to the empty location which ends
   the previous symbol: RHS[0] (always defined).  */

#define YYRHSLOC(Rhs, K) ((Rhs)[K])
#ifndef YYLLOC_DEFAULT
# define YYLLOC_DEFAULT(Current, Rhs, N)				\
    do									\
      if (YYID (N))                                                    \
	{								\
	  (Current).first_line   = YYRHSLOC (Rhs, 1).first_line;	\
	  (Current).first_column = YYRHSLOC (Rhs, 1).first_column;	\
	  (Current).last_line    = YYRHSLOC (Rhs, N).last_line;		\
	  (Current).last_column  = YYRHSLOC (Rhs, N).last_column;	\
	}								\
      else								\
	{								\
	  (Current).first_line   = (Current).last_line   =		\
	    YYRHSLOC (Rhs, 0).last_line;				\
	  (Current).first_column = (Current).last_column =		\
	    YYRHSLOC (Rhs, 0).last_column;				\
	}								\
    while (YYID (0))
#endif


/* YY_LOCATION_PRINT -- Print the location on the stream.
   This macro was not mandated originally: define only if we know
   we won't break user code: when these are the locations we know.  */

#ifndef YY_LOCATION_PRINT
# if defined YYLTYPE_IS_TRIVIAL && YYLTYPE_IS_TRIVIAL
#  define YY_LOCATION_PRINT(File, Loc)			\
     fprintf (File, "%d.%d-%d.%d",			\
	      (Loc).first_line, (Loc).first_column,	\
	      (Loc).last_line,  (Loc).last_column)
# else
#  define YY_LOCATION_PRINT(File, Loc) ((void) 0)
# endif
#endif


/* YYLEX -- calling `yylex' with the right arguments.  */

#ifdef YYLEX_PARAM
# define YYLEX yylex (YYLEX_PARAM)
#else
# define YYLEX yylex ()
#endif

/* Enable debugging if requested.  */
#if YYDEBUG

# ifndef YYFPRINTF
#  include <stdio.h> /* INFRINGES ON USER NAME SPACE */
#  define YYFPRINTF fprintf
# endif

# define YYDPRINTF(Args)			\
do {						\
  if (yydebug)					\
    YYFPRINTF Args;				\
} while (YYID (0))

# define YY_SYMBOL_PRINT(Title, Type, Value, Location)			  \
do {									  \
  if (yydebug)								  \
    {									  \
      YYFPRINTF (stderr, "%s ", Title);					  \
      yy_symbol_print (stderr,						  \
		  Type, Value); \
      YYFPRINTF (stderr, "\n");						  \
    }									  \
} while (YYID (0))


/*--------------------------------.
| Print this symbol on YYOUTPUT.  |
`--------------------------------*/

/*ARGSUSED*/
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static void
yy_symbol_value_print (FILE *yyoutput, int yytype, YYSTYPE const * const yyvaluep)
#else
static void
yy_symbol_value_print (yyoutput, yytype, yyvaluep)
    FILE *yyoutput;
    int yytype;
    YYSTYPE const * const yyvaluep;
#endif
{
  if (!yyvaluep)
    return;
# ifdef YYPRINT
  if (yytype < YYNTOKENS)
    YYPRINT (yyoutput, yytoknum[yytype], *yyvaluep);
# else
  YYUSE (yyoutput);
# endif
  switch (yytype)
    {
      default:
	break;
    }
}


/*--------------------------------.
| Print this symbol on YYOUTPUT.  |
`--------------------------------*/

#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static void
yy_symbol_print (FILE *yyoutput, int yytype, YYSTYPE const * const yyvaluep)
#else
static void
yy_symbol_print (yyoutput, yytype, yyvaluep)
    FILE *yyoutput;
    int yytype;
    YYSTYPE const * const yyvaluep;
#endif
{
  if (yytype < YYNTOKENS)
    YYFPRINTF (yyoutput, "token %s (", yytname[yytype]);
  else
    YYFPRINTF (yyoutput, "nterm %s (", yytname[yytype]);

  yy_symbol_value_print (yyoutput, yytype, yyvaluep);
  YYFPRINTF (yyoutput, ")");
}

/*------------------------------------------------------------------.
| yy_stack_print -- Print the state stack from its BOTTOM up to its |
| TOP (included).                                                   |
`------------------------------------------------------------------*/

#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static void
yy_stack_print (yytype_int16 *bottom, yytype_int16 *top)
#else
static void
yy_stack_print (bottom, top)
    yytype_int16 *bottom;
    yytype_int16 *top;
#endif
{
  YYFPRINTF (stderr, "Stack now");
  for (; bottom <= top; ++bottom)
    YYFPRINTF (stderr, " %d", *bottom);
  YYFPRINTF (stderr, "\n");
}

# define YY_STACK_PRINT(Bottom, Top)				\
do {								\
  if (yydebug)							\
    yy_stack_print ((Bottom), (Top));				\
} while (YYID (0))


/*------------------------------------------------.
| Report that the YYRULE is going to be reduced.  |
`------------------------------------------------*/

#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static void
yy_reduce_print (YYSTYPE *yyvsp, int yyrule)
#else
static void
yy_reduce_print (yyvsp, yyrule)
    YYSTYPE *yyvsp;
    int yyrule;
#endif
{
  int yynrhs = yyr2[yyrule];
  int yyi;
  unsigned long int yylno = yyrline[yyrule];
  YYFPRINTF (stderr, "Reducing stack by rule %d (line %lu):\n",
	     yyrule - 1, yylno);
  /* The symbols being reduced.  */
  for (yyi = 0; yyi < yynrhs; yyi++)
    {
      fprintf (stderr, "   $%d = ", yyi + 1);
      yy_symbol_print (stderr, yyrhs[yyprhs[yyrule] + yyi],
		       &(yyvsp[(yyi + 1) - (yynrhs)])
		       		       );
      fprintf (stderr, "\n");
    }
}

# define YY_REDUCE_PRINT(Rule)		\
do {					\
  if (yydebug)				\
    yy_reduce_print (yyvsp, Rule); \
} while (YYID (0))

/* Nonzero means print parse trace.  It is left uninitialized so that
   multiple parsers can coexist.  */
int yydebug;
#else /* !YYDEBUG */
# define YYDPRINTF(Args)
# define YY_SYMBOL_PRINT(Title, Type, Value, Location)
# define YY_STACK_PRINT(Bottom, Top)
# define YY_REDUCE_PRINT(Rule)
#endif /* !YYDEBUG */


/* YYINITDEPTH -- initial size of the parser's stacks.  */
#ifndef	YYINITDEPTH
# define YYINITDEPTH 200
#endif

/* YYMAXDEPTH -- maximum size the stacks can grow to (effective only
   if the built-in stack extension method is used).

   Do not make this value too large; the results are undefined if
   YYSTACK_ALLOC_MAXIMUM < YYSTACK_BYTES (YYMAXDEPTH)
   evaluated with infinite-precision integer arithmetic.  */

#ifndef YYMAXDEPTH
# define YYMAXDEPTH 10000
#endif



#if YYERROR_VERBOSE

# ifndef yystrlen
#  if defined __GLIBC__ && defined _STRING_H
#   define yystrlen strlen
#  else
/* Return the length of YYSTR.  */
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static YYSIZE_T
yystrlen (const char *yystr)
#else
static YYSIZE_T
yystrlen (yystr)
    const char *yystr;
#endif
{
  YYSIZE_T yylen;
  for (yylen = 0; yystr[yylen]; yylen++)
    continue;
  return yylen;
}
#  endif
# endif

# ifndef yystpcpy
#  if defined __GLIBC__ && defined _STRING_H && defined _GNU_SOURCE
#   define yystpcpy stpcpy
#  else
/* Copy YYSRC to YYDEST, returning the address of the terminating '\0' in
   YYDEST.  */
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static char *
yystpcpy (char *yydest, const char *yysrc)
#else
static char *
yystpcpy (yydest, yysrc)
    char *yydest;
    const char *yysrc;
#endif
{
  char *yyd = yydest;
  const char *yys = yysrc;

  while ((*yyd++ = *yys++) != '\0')
    continue;

  return yyd - 1;
}
#  endif
# endif

# ifndef yytnamerr
/* Copy to YYRES the contents of YYSTR after stripping away unnecessary
   quotes and backslashes, so that it's suitable for yyerror.  The
   heuristic is that double-quoting is unnecessary unless the string
   contains an apostrophe, a comma, or backslash (other than
   backslash-backslash).  YYSTR is taken from yytname.  If YYRES is
   null, do not copy; instead, return the length of what the result
   would have been.  */
static YYSIZE_T
yytnamerr (char *yyres, const char *yystr)
{
  if (*yystr == '"')
    {
      YYSIZE_T yyn = 0;
      char const *yyp = yystr;

      for (;;)
	switch (*++yyp)
	  {
	  case '\'':
	  case ',':
	    goto do_not_strip_quotes;

	  case '\\':
	    if (*++yyp != '\\')
	      goto do_not_strip_quotes;
	    /* Fall through.  */
	  default:
	    if (yyres)
	      yyres[yyn] = *yyp;
	    yyn++;
	    break;

	  case '"':
	    if (yyres)
	      yyres[yyn] = '\0';
	    return yyn;
	  }
    do_not_strip_quotes: ;
    }

  if (! yyres)
    return yystrlen (yystr);

  return yystpcpy (yyres, yystr) - yyres;
}
# endif

/* Copy into YYRESULT an error message about the unexpected token
   YYCHAR while in state YYSTATE.  Return the number of bytes copied,
   including the terminating null byte.  If YYRESULT is null, do not
   copy anything; just return the number of bytes that would be
   copied.  As a special case, return 0 if an ordinary "syntax error"
   message will do.  Return YYSIZE_MAXIMUM if overflow occurs during
   size calculation.  */
static YYSIZE_T
yysyntax_error (char *yyresult, int yystate, int yychar)
{
  int yyn = yypact[yystate];

  if (! (YYPACT_NINF < yyn && yyn <= YYLAST))
    return 0;
  else
    {
      int yytype = YYTRANSLATE (yychar);
      YYSIZE_T yysize0 = yytnamerr (0, yytname[yytype]);
      YYSIZE_T yysize = yysize0;
      YYSIZE_T yysize1;
      int yysize_overflow = 0;
      enum { YYERROR_VERBOSE_ARGS_MAXIMUM = 5 };
      char const *yyarg[YYERROR_VERBOSE_ARGS_MAXIMUM];
      int yyx;

# if 0
      /* This is so xgettext sees the translatable formats that are
	 constructed on the fly.  */
      YY_("syntax error, unexpected %s");
      YY_("syntax error, unexpected %s, expecting %s");
      YY_("syntax error, unexpected %s, expecting %s or %s");
      YY_("syntax error, unexpected %s, expecting %s or %s or %s");
      YY_("syntax error, unexpected %s, expecting %s or %s or %s or %s");
# endif
      char *yyfmt;
      char const *yyf;
      static char const yyunexpected[] = "syntax error, unexpected %s";
      static char const yyexpecting[] = ", expecting %s";
      static char const yyor[] = " or %s";
      char yyformat[sizeof yyunexpected
		    + sizeof yyexpecting - 1
		    + ((YYERROR_VERBOSE_ARGS_MAXIMUM - 2)
		       * (sizeof yyor - 1))];
      char const *yyprefix = yyexpecting;

      /* Start YYX at -YYN if negative to avoid negative indexes in
	 YYCHECK.  */
      int yyxbegin = yyn < 0 ? -yyn : 0;

      /* Stay within bounds of both yycheck and yytname.  */
      int yychecklim = YYLAST - yyn + 1;
      int yyxend = yychecklim < YYNTOKENS ? yychecklim : YYNTOKENS;
      int yycount = 1;

      yyarg[0] = yytname[yytype];
      yyfmt = yystpcpy (yyformat, yyunexpected);

      for (yyx = yyxbegin; yyx < yyxend; ++yyx)
	if (yycheck[yyx + yyn] == yyx && yyx != YYTERROR)
	  {
	    if (yycount == YYERROR_VERBOSE_ARGS_MAXIMUM)
	      {
		yycount = 1;
		yysize = yysize0;
		yyformat[sizeof yyunexpected - 1] = '\0';
		break;
	      }
	    yyarg[yycount++] = yytname[yyx];
	    yysize1 = yysize + yytnamerr (0, yytname[yyx]);
	    yysize_overflow |= (yysize1 < yysize);
	    yysize = yysize1;
	    yyfmt = yystpcpy (yyfmt, yyprefix);
	    yyprefix = yyor;
	  }

      yyf = YY_(yyformat);
      yysize1 = yysize + yystrlen (yyf);
      yysize_overflow |= (yysize1 < yysize);
      yysize = yysize1;

      if (yysize_overflow)
	return YYSIZE_MAXIMUM;

      if (yyresult)
	{
	  /* Avoid sprintf, as that infringes on the user's name space.
	     Don't have undefined behavior even if the translation
	     produced a string with the wrong number of "%s"s.  */
	  char *yyp = yyresult;
	  int yyi = 0;
	  while ((*yyp = *yyf) != '\0')
	    {
	      if (*yyp == '%' && yyf[1] == 's' && yyi < yycount)
		{
		  yyp += yytnamerr (yyp, yyarg[yyi++]);
		  yyf += 2;
		}
	      else
		{
		  yyp++;
		  yyf++;
		}
	    }
	}
      return yysize;
    }
}
#endif /* YYERROR_VERBOSE */


/*-----------------------------------------------.
| Release the memory associated to this symbol.  |
`-----------------------------------------------*/

/*ARGSUSED*/
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
static void
yydestruct (const char *yymsg, int yytype, YYSTYPE *yyvaluep)
#else
static void
yydestruct (yymsg, yytype, yyvaluep)
    const char *yymsg;
    int yytype;
    YYSTYPE *yyvaluep;
#endif
{
  YYUSE (yyvaluep);

  if (!yymsg)
    yymsg = "Deleting";
  YY_SYMBOL_PRINT (yymsg, yytype, yyvaluep, yylocationp);

  switch (yytype)
    {

      default:
	break;
    }
}


/* Prevent warnings from -Wmissing-prototypes.  */

#ifdef YYPARSE_PARAM
#if defined __STDC__ || defined __cplusplus
int yyparse (void *YYPARSE_PARAM);
#else
int yyparse ();
#endif
#else /* ! YYPARSE_PARAM */
#if defined __STDC__ || defined __cplusplus
int yyparse (void);
#else
int yyparse ();
#endif
#endif /* ! YYPARSE_PARAM */



/* The look-ahead symbol.  */
int yychar;

/* The semantic value of the look-ahead symbol.  */
YYSTYPE yylval;

/* Number of syntax errors so far.  */
int yynerrs;



/*----------.
| yyparse.  |
`----------*/

#ifdef YYPARSE_PARAM
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
int
yyparse (void *YYPARSE_PARAM)
#else
int
yyparse (YYPARSE_PARAM)
    void *YYPARSE_PARAM;
#endif
#else /* ! YYPARSE_PARAM */
#if (defined __STDC__ || defined __C99__FUNC__ \
     || defined __cplusplus || defined _MSC_VER)
int
yyparse (void)
#else
int
yyparse ()

#endif
#endif
{
  
  int yystate;
  int yyn;
  int yyresult;
  /* Number of tokens to shift before error messages enabled.  */
  int yyerrstatus;
  /* Look-ahead token as an internal (translated) token number.  */
  int yytoken = 0;
#if YYERROR_VERBOSE
  /* Buffer for error messages, and its allocated size.  */
  char yymsgbuf[128];
  char *yymsg = yymsgbuf;
  YYSIZE_T yymsg_alloc = sizeof yymsgbuf;
#endif

  /* Three stacks and their tools:
     `yyss': related to states,
     `yyvs': related to semantic values,
     `yyls': related to locations.

     Refer to the stacks thru separate pointers, to allow yyoverflow
     to reallocate them elsewhere.  */

  /* The state stack.  */
  yytype_int16 yyssa[YYINITDEPTH];
  yytype_int16 *yyss = yyssa;
  yytype_int16 *yyssp;

  /* The semantic value stack.  */
  YYSTYPE yyvsa[YYINITDEPTH];
  YYSTYPE *yyvs = yyvsa;
  YYSTYPE *yyvsp;



#define YYPOPSTACK(N)   (yyvsp -= (N), yyssp -= (N))

  YYSIZE_T yystacksize = YYINITDEPTH;

  /* The variables used to return semantic value and location from the
     action routines.  */
  YYSTYPE yyval;


  /* The number of symbols on the RHS of the reduced rule.
     Keep to zero when no symbol should be popped.  */
  int yylen = 0;

  YYDPRINTF ((stderr, "Starting parse\n"));

  yystate = 0;
  yyerrstatus = 0;
  yynerrs = 0;
  yychar = YYEMPTY;		/* Cause a token to be read.  */

  /* Initialize stack pointers.
     Waste one element of value and location stack
     so that they stay on the same level as the state stack.
     The wasted elements are never initialized.  */

  yyssp = yyss;
  yyvsp = yyvs;

  goto yysetstate;

/*------------------------------------------------------------.
| yynewstate -- Push a new state, which is found in yystate.  |
`------------------------------------------------------------*/
 yynewstate:
  /* In all cases, when you get here, the value and location stacks
     have just been pushed.  So pushing a state here evens the stacks.  */
  yyssp++;

 yysetstate:
  *yyssp = yystate;

  if (yyss + yystacksize - 1 <= yyssp)
    {
      /* Get the current used size of the three stacks, in elements.  */
      YYSIZE_T yysize = yyssp - yyss + 1;

#ifdef yyoverflow
      {
	/* Give user a chance to reallocate the stack.  Use copies of
	   these so that the &'s don't force the real ones into
	   memory.  */
	YYSTYPE *yyvs1 = yyvs;
	yytype_int16 *yyss1 = yyss;


	/* Each stack pointer address is followed by the size of the
	   data in use in that stack, in bytes.  This used to be a
	   conditional around just the two extra args, but that might
	   be undefined if yyoverflow is a macro.  */
	yyoverflow (YY_("memory exhausted"),
		    &yyss1, yysize * sizeof (*yyssp),
		    &yyvs1, yysize * sizeof (*yyvsp),

		    &yystacksize);

	yyss = yyss1;
	yyvs = yyvs1;
      }
#else /* no yyoverflow */
# ifndef YYSTACK_RELOCATE
      goto yyexhaustedlab;
# else
      /* Extend the stack our own way.  */
      if (YYMAXDEPTH <= yystacksize)
	goto yyexhaustedlab;
      yystacksize *= 2;
      if (YYMAXDEPTH < yystacksize)
	yystacksize = YYMAXDEPTH;

      {
	yytype_int16 *yyss1 = yyss;
	union yyalloc *yyptr =
	  (union yyalloc *) YYSTACK_ALLOC (YYSTACK_BYTES (yystacksize));
	if (! yyptr)
	  goto yyexhaustedlab;
	YYSTACK_RELOCATE (yyss);
	YYSTACK_RELOCATE (yyvs);

#  undef YYSTACK_RELOCATE
	if (yyss1 != yyssa)
	  YYSTACK_FREE (yyss1);
      }
# endif
#endif /* no yyoverflow */

      yyssp = yyss + yysize - 1;
      yyvsp = yyvs + yysize - 1;


      YYDPRINTF ((stderr, "Stack size increased to %lu\n",
		  (unsigned long int) yystacksize));

      if (yyss + yystacksize - 1 <= yyssp)
	YYABORT;
    }

  YYDPRINTF ((stderr, "Entering state %d\n", yystate));

  goto yybackup;

/*-----------.
| yybackup.  |
`-----------*/
yybackup:

  /* Do appropriate processing given the current state.  Read a
     look-ahead token if we need one and don't already have one.  */

  /* First try to decide what to do without reference to look-ahead token.  */
  yyn = yypact[yystate];
  if (yyn == YYPACT_NINF)
    goto yydefault;

  /* Not known => get a look-ahead token if don't already have one.  */

  /* YYCHAR is either YYEMPTY or YYEOF or a valid look-ahead symbol.  */
  if (yychar == YYEMPTY)
    {
      YYDPRINTF ((stderr, "Reading a token: "));
      yychar = YYLEX;
    }

  if (yychar <= YYEOF)
    {
      yychar = yytoken = YYEOF;
      YYDPRINTF ((stderr, "Now at end of input.\n"));
    }
  else
    {
      yytoken = YYTRANSLATE (yychar);
      YY_SYMBOL_PRINT ("Next token is", yytoken, &yylval, &yylloc);
    }

  /* If the proper action on seeing token YYTOKEN is to reduce or to
     detect an error, take that action.  */
  yyn += yytoken;
  if (yyn < 0 || YYLAST < yyn || yycheck[yyn] != yytoken)
    goto yydefault;
  yyn = yytable[yyn];
  if (yyn <= 0)
    {
      if (yyn == 0 || yyn == YYTABLE_NINF)
	goto yyerrlab;
      yyn = -yyn;
      goto yyreduce;
    }

  if (yyn == YYFINAL)
    YYACCEPT;

  /* Count tokens shifted since error; after three, turn off error
     status.  */
  if (yyerrstatus)
    yyerrstatus--;

  /* Shift the look-ahead token.  */
  YY_SYMBOL_PRINT ("Shifting", yytoken, &yylval, &yylloc);

  /* Discard the shifted token unless it is eof.  */
  if (yychar != YYEOF)
    yychar = YYEMPTY;

  yystate = yyn;
  *++yyvsp = yylval;

  goto yynewstate;


/*-----------------------------------------------------------.
| yydefault -- do the default action for the current state.  |
`-----------------------------------------------------------*/
yydefault:
  yyn = yydefact[yystate];
  if (yyn == 0)
    goto yyerrlab;
  goto yyreduce;


/*-----------------------------.
| yyreduce -- Do a reduction.  |
`-----------------------------*/
yyreduce:
  /* yyn is the number of a rule to reduce with.  */
  yylen = yyr2[yyn];

  /* If YYLEN is nonzero, implement the default value of the action:
     `$$ = $1'.

     Otherwise, the following line sets YYVAL to garbage.
     This behavior is undocumented and Bison
     users should not rely upon it.  Assigning to YYVAL
     unconditionally makes the parser a bit smaller, and it avoids a
     GCC warning that YYVAL may be used uninitialized.  */
  yyval = yyvsp[1-yylen];


  YY_REDUCE_PRINT (yyn);
  switch (yyn)
    {
        case 14:
#line 201 "parser.y"
    {
    register statement_t *st = stAlloc();

    st->stKind = skRoutine;
    st->stRoutine = (yyvsp[(1) - (2)].routine);
    rtCheckRoutine((yyvsp[(1) - (2)].routine));
    if (BeVerbose)
	rtPrintRoutine((yyvsp[(1) - (2)].routine));
;}
    break;

  case 15:
#line 211 "parser.y"
    { rtSkip(); ;}
    break;

  case 19:
#line 216 "parser.y"
    { yyerrok; ;}
    break;

  case 20:
#line 221 "parser.y"
    {
    if (BeVerbose)
    {
	printf("Subsystem %s: base = %u%s%s\n\n",
	       SubsystemName, SubsystemBase,
	       IsKernelUser ? ", KernelUser" : "",
	       IsKernelServer ? ", KernelServer" : "");
    }
;}
    break;

  case 21:
#line 233 "parser.y"
    {
    if (SubsystemName != strNULL)
    {
	warn("previous Subsystem decl (of %s) will be ignored", SubsystemName);
	IsKernelUser = FALSE;
	IsKernelServer = FALSE;
	strfree(SubsystemName);
    }
;}
    break;

  case 24:
#line 249 "parser.y"
    {
    if (IsKernelUser)
	warn("duplicate KernelUser keyword");
    if (!UseMsgRPC) 
    {
	warn("with KernelUser the -R option is meaningless");
	UseMsgRPC = TRUE;
    }
    IsKernelUser = TRUE;
;}
    break;

  case 25:
#line 260 "parser.y"
    {
    if (IsKernelServer)
	warn("duplicate KernelServer keyword");
    IsKernelServer = TRUE;
;}
    break;

  case 26:
#line 267 "parser.y"
    { SubsystemName = (yyvsp[(1) - (1)].identifier); ;}
    break;

  case 27:
#line 270 "parser.y"
    { SubsystemBase = (yyvsp[(1) - (1)].number); ;}
    break;

  case 28:
#line 274 "parser.y"
    {
    if (streql((yyvsp[(3) - (3)].string), "MACH_MSG_OPTION_NONE"))
    {
	MsgOption = strNULL;
	if (BeVerbose)
	    printf("MsgOption: canceled\n\n");
    }
    else
    {
	MsgOption = (yyvsp[(3) - (3)].string);
	if (BeVerbose)
	    printf("MsgOption %s\n\n",(yyvsp[(3) - (3)].string));
    }
;}
    break;

  case 29:
#line 291 "parser.y"
    {UserTypeLimit = (yyvsp[(2) - (2)].number); ;}
    break;

  case 30:
#line 294 "parser.y"
    {MaxMessSizeOnStack = (yyvsp[(2) - (2)].number); ;}
    break;

  case 31:
#line 298 "parser.y"
    {
    WaitTime = (yyvsp[(3) - (3)].string);
    if (BeVerbose)
	printf("WaitTime %s\n\n", WaitTime);
;}
    break;

  case 32:
#line 304 "parser.y"
    {
    WaitTime = strNULL;
    if (BeVerbose)
	printf("NoWaitTime\n\n");
;}
    break;

  case 33:
#line 312 "parser.y"
    {
    ErrorProc = (yyvsp[(2) - (2)].identifier);
    if (BeVerbose)
	printf("ErrorProc %s\n\n", ErrorProc);
;}
    break;

  case 34:
#line 320 "parser.y"
    {
    ServerPrefix = (yyvsp[(2) - (2)].identifier);
    if (BeVerbose)
	printf("ServerPrefix %s\n\n", ServerPrefix);
;}
    break;

  case 35:
#line 328 "parser.y"
    {
    UserPrefix = (yyvsp[(2) - (2)].identifier);
    if (BeVerbose)
	printf("UserPrefix %s\n\n", UserPrefix);
;}
    break;

  case 36:
#line 336 "parser.y"
    {
    ServerDemux = (yyvsp[(2) - (2)].identifier);
    if (BeVerbose)
	printf("ServerDemux %s\n\n", ServerDemux);
;}
    break;

  case 37:
#line 344 "parser.y"
    {
    register statement_t *st = stAlloc();
    st->stKind = (yyvsp[(2) - (3)].statement_kind);
    st->stFileName = (yyvsp[(3) - (3)].string);

    if (BeVerbose)
	printf("%s %s\n\n", import_name((yyvsp[(2) - (3)].statement_kind)), (yyvsp[(3) - (3)].string));
;}
    break;

  case 38:
#line 354 "parser.y"
    { (yyval.statement_kind) = skImport; ;}
    break;

  case 39:
#line 355 "parser.y"
    { (yyval.statement_kind) = skUImport; ;}
    break;

  case 40:
#line 356 "parser.y"
    { (yyval.statement_kind) = skSImport; ;}
    break;

  case 41:
#line 357 "parser.y"
    { (yyval.statement_kind) = skIImport; ;}
    break;

  case 42:
#line 358 "parser.y"
    { (yyval.statement_kind) = skDImport; ;}
    break;

  case 43:
#line 362 "parser.y"
    {
    if (RCSId != strNULL)
	warn("previous RCS decl will be ignored");
    if (BeVerbose)
	printf("RCSId %s\n\n", (yyvsp[(3) - (3)].string));
    RCSId = (yyvsp[(3) - (3)].string);
;}
    break;

  case 44:
#line 372 "parser.y"
    {
    register identifier_t name = (yyvsp[(2) - (2)].type)->itName;

    if (itLookUp(name) != itNULL)
	warn("overriding previous definition of %s", name);
    itInsert(name, (yyvsp[(2) - (2)].type));
;}
    break;

  case 45:
#line 382 "parser.y"
    { itTypeDecl((yyvsp[(1) - (3)].identifier), (yyval.type) = (yyvsp[(3) - (3)].type)); ;}
    break;

  case 46:
#line 386 "parser.y"
    { (yyval.type) = itResetType((yyvsp[(1) - (1)].type)); ;}
    break;

  case 47:
#line 389 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (8)].type);

    if (((yyval.type)->itTransType != strNULL) && !streql((yyval.type)->itTransType, (yyvsp[(4) - (8)].identifier)))
	warn("conflicting translation types (%s, %s)",
	     (yyval.type)->itTransType, (yyvsp[(4) - (8)].identifier));
    (yyval.type)->itTransType = (yyvsp[(4) - (8)].identifier);

    if (((yyval.type)->itInTrans != strNULL) && !streql((yyval.type)->itInTrans, (yyvsp[(5) - (8)].identifier)))
	warn("conflicting in-translation functions (%s, %s)",
	     (yyval.type)->itInTrans, (yyvsp[(5) - (8)].identifier));
    (yyval.type)->itInTrans = (yyvsp[(5) - (8)].identifier);

    if (((yyval.type)->itServerType != strNULL) && !streql((yyval.type)->itServerType, (yyvsp[(7) - (8)].identifier)))
	warn("conflicting server types (%s, %s)",
	     (yyval.type)->itServerType, (yyvsp[(7) - (8)].identifier));
    (yyval.type)->itServerType = (yyvsp[(7) - (8)].identifier);
;}
    break;

  case 48:
#line 409 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (8)].type);

    if (((yyval.type)->itServerType != strNULL) && !streql((yyval.type)->itServerType, (yyvsp[(4) - (8)].identifier)))
	warn("conflicting server types (%s, %s)",
	     (yyval.type)->itServerType, (yyvsp[(4) - (8)].identifier));
    (yyval.type)->itServerType = (yyvsp[(4) - (8)].identifier);

    if (((yyval.type)->itOutTrans != strNULL) && !streql((yyval.type)->itOutTrans, (yyvsp[(5) - (8)].identifier)))
	warn("conflicting out-translation functions (%s, %s)",
	     (yyval.type)->itOutTrans, (yyvsp[(5) - (8)].identifier));
    (yyval.type)->itOutTrans = (yyvsp[(5) - (8)].identifier);

    if (((yyval.type)->itTransType != strNULL) && !streql((yyval.type)->itTransType, (yyvsp[(7) - (8)].identifier)))
	warn("conflicting translation types (%s, %s)",
	     (yyval.type)->itTransType, (yyvsp[(7) - (8)].identifier));
    (yyval.type)->itTransType = (yyvsp[(7) - (8)].identifier);
;}
    break;

  case 49:
#line 429 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (7)].type);

    if (((yyval.type)->itDestructor != strNULL) && !streql((yyval.type)->itDestructor, (yyvsp[(4) - (7)].identifier)))
	warn("conflicting destructor functions (%s, %s)",
	     (yyval.type)->itDestructor, (yyvsp[(4) - (7)].identifier));
    (yyval.type)->itDestructor = (yyvsp[(4) - (7)].identifier);

    if (((yyval.type)->itTransType != strNULL) && !streql((yyval.type)->itTransType, (yyvsp[(6) - (7)].identifier)))
	warn("conflicting translation types (%s, %s)",
	     (yyval.type)->itTransType, (yyvsp[(6) - (7)].identifier));
    (yyval.type)->itTransType = (yyvsp[(6) - (7)].identifier);
;}
    break;

  case 50:
#line 443 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (4)].type);

    if (((yyval.type)->itUserType != strNULL) && !streql((yyval.type)->itUserType, (yyvsp[(4) - (4)].identifier)))
	warn("conflicting user types (%s, %s)",
	     (yyval.type)->itUserType, (yyvsp[(4) - (4)].identifier));
    (yyval.type)->itUserType = (yyvsp[(4) - (4)].identifier);

    if (((yyval.type)->itServerType != strNULL) && !streql((yyval.type)->itServerType, (yyvsp[(4) - (4)].identifier)))
	warn("conflicting server types (%s, %s)",
	     (yyval.type)->itServerType, (yyvsp[(4) - (4)].identifier));
    (yyval.type)->itServerType = (yyvsp[(4) - (4)].identifier);
;}
    break;

  case 51:
#line 457 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (4)].type);

    if (((yyval.type)->itUserType != strNULL) && !streql((yyval.type)->itUserType, (yyvsp[(4) - (4)].identifier)))
	warn("conflicting user types (%s, %s)",
	     (yyval.type)->itUserType, (yyvsp[(4) - (4)].identifier));
    (yyval.type)->itUserType = (yyvsp[(4) - (4)].identifier);
;}
    break;

  case 52:
#line 467 "parser.y"
    {
    (yyval.type) = (yyvsp[(1) - (4)].type);

    if (((yyval.type)->itServerType != strNULL) && !streql((yyval.type)->itServerType, (yyvsp[(4) - (4)].identifier)))
	warn("conflicting server types (%s, %s)",
	     (yyval.type)->itServerType, (yyvsp[(4) - (4)].identifier));
    (yyval.type)->itServerType = (yyvsp[(4) - (4)].identifier);
;}
    break;

  case 53:
#line 478 "parser.y"
    { (yyval.type) = (yyvsp[(1) - (1)].type); ;}
    break;

  case 54:
#line 480 "parser.y"
    { (yyval.type) = (yyvsp[(1) - (1)].type); ;}
    break;

  case 55:
#line 482 "parser.y"
    { (yyval.type) = itVarArrayDecl((yyvsp[(1) - (2)].number), (yyvsp[(2) - (2)].type)); ;}
    break;

  case 56:
#line 484 "parser.y"
    { (yyval.type) = itArrayDecl((yyvsp[(1) - (2)].number), (yyvsp[(2) - (2)].type)); ;}
    break;

  case 57:
#line 486 "parser.y"
    { (yyval.type) = itPtrDecl((yyvsp[(2) - (2)].type)); ;}
    break;

  case 58:
#line 488 "parser.y"
    { (yyval.type) = itStructDecl((yyvsp[(1) - (2)].number), (yyvsp[(2) - (2)].type)); ;}
    break;

  case 59:
#line 490 "parser.y"
    { (yyval.type) = (yyvsp[(1) - (1)].type); ;}
    break;

  case 60:
#line 492 "parser.y"
    { (yyval.type) = (yyvsp[(1) - (1)].type); ;}
    break;

  case 61:
#line 496 "parser.y"
    { (yyval.type) = itNativeType((yyvsp[(3) - (4)].identifier), TRUE, 0); ;}
    break;

  case 62:
#line 499 "parser.y"
    { (yyval.type) = itNativeType((yyvsp[(3) - (6)].identifier), TRUE, (yyvsp[(5) - (6)].identifier)); ;}
    break;

  case 63:
#line 501 "parser.y"
    { (yyval.type) = itNativeType((yyvsp[(3) - (4)].identifier), FALSE, 0); ;}
    break;

  case 64:
#line 505 "parser.y"
    {
    (yyval.type) = itShortDecl((yyvsp[(1) - (1)].symtype).innumber, (yyvsp[(1) - (1)].symtype).instr,
		     (yyvsp[(1) - (1)].symtype).outnumber, (yyvsp[(1) - (1)].symtype).outstr,
		     (yyvsp[(1) - (1)].symtype).size);
;}
    break;

  case 65:
#line 512 "parser.y"
    {
    error("Long form type declarations aren't allowed anylonger\n");
;}
    break;

  case 66:
#line 518 "parser.y"
    {
    (yyval.symtype).innumber = (yyval.symtype).outnumber = (yyvsp[(1) - (1)].number);
    (yyval.symtype).instr = (yyval.symtype).outstr = strNULL;
    (yyval.symtype).size = 0;
;}
    break;

  case 67:
#line 524 "parser.y"
    { (yyval.symtype) = (yyvsp[(1) - (1)].symtype); ;}
    break;

  case 68:
#line 528 "parser.y"
    { (yyval.symtype) = (yyvsp[(1) - (1)].symtype); ;}
    break;

  case 69:
#line 530 "parser.y"
    {
    if ((yyvsp[(1) - (3)].symtype).size != (yyvsp[(3) - (3)].symtype).size)
    {
	if ((yyvsp[(1) - (3)].symtype).size == 0)
	    (yyval.symtype).size = (yyvsp[(3) - (3)].symtype).size;
	else if ((yyvsp[(3) - (3)].symtype).size == 0)
	    (yyval.symtype).size = (yyvsp[(1) - (3)].symtype).size;
	else
	{
	    error("sizes in IPCTypes (%d, %d) aren't equal",
		  (yyvsp[(1) - (3)].symtype).size, (yyvsp[(3) - (3)].symtype).size);
	    (yyval.symtype).size = 0;
	}
    }
    else
	(yyval.symtype).size = (yyvsp[(1) - (3)].symtype).size;
    (yyval.symtype).innumber = (yyvsp[(1) - (3)].symtype).innumber;
    (yyval.symtype).instr = (yyvsp[(1) - (3)].symtype).instr;
    (yyval.symtype).outnumber = (yyvsp[(3) - (3)].symtype).outnumber;
    (yyval.symtype).outstr = (yyvsp[(3) - (3)].symtype).outstr;
;}
    break;

  case 70:
#line 554 "parser.y"
    { (yyval.type) = itPrevDecl((yyvsp[(1) - (1)].identifier)); ;}
    break;

  case 71:
#line 558 "parser.y"
    { (yyval.number) = 0; ;}
    break;

  case 72:
#line 560 "parser.y"
    { (yyval.number) = 0; ;}
    break;

  case 73:
#line 563 "parser.y"
    { (yyval.number) = (yyvsp[(5) - (7)].number); ;}
    break;

  case 74:
#line 567 "parser.y"
    { (yyval.number) = (yyvsp[(3) - (5)].number); ;}
    break;

  case 75:
#line 571 "parser.y"
    { (yyval.number) = (yyvsp[(3) - (5)].number); ;}
    break;

  case 76:
#line 575 "parser.y"
    { (yyval.type) = itCStringDecl((yyvsp[(3) - (4)].number), FALSE); ;}
    break;

  case 77:
#line 578 "parser.y"
    { (yyval.type) = itCStringDecl((yyvsp[(5) - (6)].number), TRUE); ;}
    break;

  case 78:
#line 582 "parser.y"
    { (yyval.identifier) = (yyvsp[(1) - (1)].identifier); ;}
    break;

  case 79:
#line 584 "parser.y"
    { (yyval.identifier) = strphrase((yyvsp[(1) - (2)].identifier), (yyvsp[(2) - (2)].identifier)); strfree((yyvsp[(2) - (2)].identifier)); ;}
    break;

  case 80:
#line 588 "parser.y"
    { (yyval.number) = (yyvsp[(1) - (3)].number) + (yyvsp[(3) - (3)].number);	;}
    break;

  case 81:
#line 590 "parser.y"
    { (yyval.number) = (yyvsp[(1) - (3)].number) - (yyvsp[(3) - (3)].number);	;}
    break;

  case 82:
#line 592 "parser.y"
    { (yyval.number) = (yyvsp[(1) - (3)].number) * (yyvsp[(3) - (3)].number);	;}
    break;

  case 83:
#line 594 "parser.y"
    { (yyval.number) = (yyvsp[(1) - (3)].number) / (yyvsp[(3) - (3)].number);	;}
    break;

  case 84:
#line 596 "parser.y"
    { (yyval.number) = (yyvsp[(1) - (1)].number);	;}
    break;

  case 85:
#line 598 "parser.y"
    { (yyval.number) = (yyvsp[(2) - (3)].number);	;}
    break;

  case 86:
#line 602 "parser.y"
    { (yyval.routine) = (yyvsp[(1) - (1)].routine); ;}
    break;

  case 87:
#line 603 "parser.y"
    { (yyval.routine) = (yyvsp[(1) - (1)].routine); ;}
    break;

  case 88:
#line 607 "parser.y"
    { (yyval.routine) = rtMakeRoutine((yyvsp[(2) - (3)].identifier), (yyvsp[(3) - (3)].argument)); ;}
    break;

  case 89:
#line 611 "parser.y"
    { (yyval.routine) = rtMakeSimpleRoutine((yyvsp[(2) - (3)].identifier), (yyvsp[(3) - (3)].argument)); ;}
    break;

  case 90:
#line 615 "parser.y"
    { (yyval.argument) = argNULL; ;}
    break;

  case 91:
#line 617 "parser.y"
    { (yyval.argument) = (yyvsp[(2) - (3)].argument); ;}
    break;

  case 92:
#line 622 "parser.y"
    { (yyval.argument) = (yyvsp[(1) - (1)].argument); ;}
    break;

  case 93:
#line 624 "parser.y"
    { (yyval.argument) = (yyvsp[(1) - (1)].argument); ;}
    break;

  case 94:
#line 626 "parser.y"
    {
    (yyval.argument) = (yyvsp[(1) - (3)].argument);
    (yyval.argument)->argNext = (yyvsp[(3) - (3)].argument);
;}
    break;

  case 95:
#line 631 "parser.y"
    {
    (yyval.argument) = (yyvsp[(1) - (3)].argument);
    (yyval.argument)->argNext = (yyvsp[(3) - (3)].argument);
;}
    break;

  case 96:
#line 638 "parser.y"
    {
    (yyval.argument) = argAlloc();
    (yyval.argument)->argKind = (yyvsp[(1) - (4)].direction);
    (yyval.argument)->argName = (yyvsp[(2) - (4)].identifier);
    (yyval.argument)->argType = (yyvsp[(3) - (4)].type);
    (yyval.argument)->argFlags = (yyvsp[(4) - (4)].flag);
    if ((yyvsp[(3) - (4)].type)->itNative)
    {
        if ((yyvsp[(1) - (4)].direction) != akIn && (yyvsp[(1) - (4)].direction) != akOut && (yyvsp[(1) - (4)].direction) != akInOut)
	    error("Illegal direction specified");
       
        if (!((yyvsp[(3) - (4)].type)->itNativePointer) && (yyvsp[(1) - (4)].direction) != akIn)
	    error("ValueOf only valid for in");

        if (((yyvsp[(3) - (4)].type)->itBadValue) != NULL && (yyvsp[(1) - (4)].direction) != akIn)
	    error("PointerToIfNot only valid for in");
    }
;}
    break;

  case 97:
#line 659 "parser.y"
    {
    (yyval.argument) = argAlloc();
    (yyval.argument)->argKind = (yyvsp[(1) - (3)].direction);
    (yyval.argument)->argName = (yyvsp[(2) - (3)].identifier);
    (yyval.argument)->argType = (yyvsp[(3) - (3)].type);
;}
    break;

  case 98:
#line 666 "parser.y"
    {
    (yyval.argument) = argAlloc();
    (yyval.argument)->argKind = (yyvsp[(1) - (5)].direction);
    (yyval.argument)->argName = (yyvsp[(2) - (5)].identifier);
    (yyval.argument)->argType = (yyvsp[(3) - (5)].type);
    (yyval.argument)->argMsgField = (yyvsp[(5) - (5)].identifier);
;}
    break;

  case 99:
#line 676 "parser.y"
    { (yyval.direction) = akNone; ;}
    break;

  case 100:
#line 677 "parser.y"
    { (yyval.direction) = akIn; ;}
    break;

  case 101:
#line 678 "parser.y"
    { (yyval.direction) = akOut; ;}
    break;

  case 102:
#line 679 "parser.y"
    { (yyval.direction) = akInOut; ;}
    break;

  case 103:
#line 680 "parser.y"
    { (yyval.direction) = akRequestPort; ;}
    break;

  case 104:
#line 681 "parser.y"
    { (yyval.direction) = akReplyPort; ;}
    break;

  case 105:
#line 682 "parser.y"
    { (yyval.direction) = akSReplyPort; ;}
    break;

  case 106:
#line 683 "parser.y"
    { (yyval.direction) = akUReplyPort; ;}
    break;

  case 107:
#line 684 "parser.y"
    { (yyval.direction) = akWaitTime; ;}
    break;

  case 108:
#line 685 "parser.y"
    { (yyval.direction) = akSendTime; ;}
    break;

  case 109:
#line 686 "parser.y"
    { (yyval.direction) = akMsgOption; ;}
    break;

  case 110:
#line 689 "parser.y"
    { (yyval.direction) = akServerImpl; ;}
    break;

  case 111:
#line 690 "parser.y"
    { (yyval.direction) = akUserImpl; ;}
    break;

  case 112:
#line 693 "parser.y"
    { (yyval.direction) = akServerSecToken; ;}
    break;

  case 113:
#line 694 "parser.y"
    { (yyval.direction) = akUserSecToken; ;}
    break;

  case 114:
#line 695 "parser.y"
    { (yyval.direction) = akMsgSeqno; ;}
    break;

  case 115:
#line 699 "parser.y"
    {
    (yyval.type) = itLookUp((yyvsp[(2) - (2)].identifier));
    if ((yyval.type) == itNULL)
	error("type '%s' not defined", (yyvsp[(2) - (2)].identifier));
;}
    break;

  case 116:
#line 705 "parser.y"
    { (yyval.type) = (yyvsp[(2) - (2)].type); ;}
    break;

  case 117:
#line 707 "parser.y"
    { (yyval.type) = (yyvsp[(2) - (2)].type); ;}
    break;

  case 118:
#line 711 "parser.y"
    { (yyval.flag) = flNone; ;}
    break;

  case 119:
#line 713 "parser.y"
    {
    if ((yyvsp[(1) - (3)].flag) & (yyvsp[(3) - (3)].flag))
	warn("redundant IPC flag ignored");
    else
	(yyval.flag) = (yyvsp[(1) - (3)].flag) | (yyvsp[(3) - (3)].flag);
;}
    break;

  case 120:
#line 720 "parser.y"
    {
    if ((yyvsp[(3) - (5)].flag) != flDealloc)
	warn("only Dealloc is variable");
    else
	(yyval.flag) = (yyvsp[(1) - (5)].flag) | flMaybeDealloc;
;}
    break;

  case 121:
#line 728 "parser.y"
    { LookString(); ;}
    break;

  case 122:
#line 732 "parser.y"
    { LookFileName(); ;}
    break;

  case 123:
#line 736 "parser.y"
    { LookQString(); ;}
    break;


/* Line 1267 of yacc.c.  */
#line 2496 "../../../hosttools/obj/migcom26/parser.c"
      default: break;
    }
  YY_SYMBOL_PRINT ("-> $$ =", yyr1[yyn], &yyval, &yyloc);

  YYPOPSTACK (yylen);
  yylen = 0;
  YY_STACK_PRINT (yyss, yyssp);

  *++yyvsp = yyval;


  /* Now `shift' the result of the reduction.  Determine what state
     that goes to, based on the state we popped back to and the rule
     number reduced by.  */

  yyn = yyr1[yyn];

  yystate = yypgoto[yyn - YYNTOKENS] + *yyssp;
  if (0 <= yystate && yystate <= YYLAST && yycheck[yystate] == *yyssp)
    yystate = yytable[yystate];
  else
    yystate = yydefgoto[yyn - YYNTOKENS];

  goto yynewstate;


/*------------------------------------.
| yyerrlab -- here on detecting error |
`------------------------------------*/
yyerrlab:
  /* If not already recovering from an error, report this error.  */
  if (!yyerrstatus)
    {
      ++yynerrs;
#if ! YYERROR_VERBOSE
      yyerror (YY_("syntax error"));
#else
      {
	YYSIZE_T yysize = yysyntax_error (0, yystate, yychar);
	if (yymsg_alloc < yysize && yymsg_alloc < YYSTACK_ALLOC_MAXIMUM)
	  {
	    YYSIZE_T yyalloc = 2 * yysize;
	    if (! (yysize <= yyalloc && yyalloc <= YYSTACK_ALLOC_MAXIMUM))
	      yyalloc = YYSTACK_ALLOC_MAXIMUM;
	    if (yymsg != yymsgbuf)
	      YYSTACK_FREE (yymsg);
	    yymsg = (char *) YYSTACK_ALLOC (yyalloc);
	    if (yymsg)
	      yymsg_alloc = yyalloc;
	    else
	      {
		yymsg = yymsgbuf;
		yymsg_alloc = sizeof yymsgbuf;
	      }
	  }

	if (0 < yysize && yysize <= yymsg_alloc)
	  {
	    (void) yysyntax_error (yymsg, yystate, yychar);
	    yyerror (yymsg);
	  }
	else
	  {
	    yyerror (YY_("syntax error"));
	    if (yysize != 0)
	      goto yyexhaustedlab;
	  }
      }
#endif
    }



  if (yyerrstatus == 3)
    {
      /* If just tried and failed to reuse look-ahead token after an
	 error, discard it.  */

      if (yychar <= YYEOF)
	{
	  /* Return failure if at end of input.  */
	  if (yychar == YYEOF)
	    YYABORT;
	}
      else
	{
	  yydestruct ("Error: discarding",
		      yytoken, &yylval);
	  yychar = YYEMPTY;
	}
    }

  /* Else will try to reuse look-ahead token after shifting the error
     token.  */
  goto yyerrlab1;


/*---------------------------------------------------.
| yyerrorlab -- error raised explicitly by YYERROR.  |
`---------------------------------------------------*/
yyerrorlab:

  /* Pacify compilers like GCC when the user code never invokes
     YYERROR and the label yyerrorlab therefore never appears in user
     code.  */
  if (/*CONSTCOND*/ 0)
     goto yyerrorlab;

  /* Do not reclaim the symbols of the rule which action triggered
     this YYERROR.  */
  YYPOPSTACK (yylen);
  yylen = 0;
  YY_STACK_PRINT (yyss, yyssp);
  yystate = *yyssp;
  goto yyerrlab1;


/*-------------------------------------------------------------.
| yyerrlab1 -- common code for both syntax error and YYERROR.  |
`-------------------------------------------------------------*/
yyerrlab1:
  yyerrstatus = 3;	/* Each real token shifted decrements this.  */

  for (;;)
    {
      yyn = yypact[yystate];
      if (yyn != YYPACT_NINF)
	{
	  yyn += YYTERROR;
	  if (0 <= yyn && yyn <= YYLAST && yycheck[yyn] == YYTERROR)
	    {
	      yyn = yytable[yyn];
	      if (0 < yyn)
		break;
	    }
	}

      /* Pop the current state because it cannot handle the error token.  */
      if (yyssp == yyss)
	YYABORT;


      yydestruct ("Error: popping",
		  yystos[yystate], yyvsp);
      YYPOPSTACK (1);
      yystate = *yyssp;
      YY_STACK_PRINT (yyss, yyssp);
    }

  if (yyn == YYFINAL)
    YYACCEPT;

  *++yyvsp = yylval;


  /* Shift the error token.  */
  YY_SYMBOL_PRINT ("Shifting", yystos[yyn], yyvsp, yylsp);

  yystate = yyn;
  goto yynewstate;


/*-------------------------------------.
| yyacceptlab -- YYACCEPT comes here.  |
`-------------------------------------*/
yyacceptlab:
  yyresult = 0;
  goto yyreturn;

/*-----------------------------------.
| yyabortlab -- YYABORT comes here.  |
`-----------------------------------*/
yyabortlab:
  yyresult = 1;
  goto yyreturn;

#ifndef yyoverflow
/*-------------------------------------------------.
| yyexhaustedlab -- memory exhaustion comes here.  |
`-------------------------------------------------*/
yyexhaustedlab:
  yyerror (YY_("memory exhausted"));
  yyresult = 2;
  /* Fall through.  */
#endif

yyreturn:
  if (yychar != YYEOF && yychar != YYEMPTY)
     yydestruct ("Cleanup: discarding lookahead",
		 yytoken, &yylval);
  /* Do not reclaim the symbols of the rule which action triggered
     this YYABORT or YYACCEPT.  */
  YYPOPSTACK (yylen);
  YY_STACK_PRINT (yyss, yyssp);
  while (yyssp != yyss)
    {
      yydestruct ("Cleanup: popping",
		  yystos[*yyssp], yyvsp);
      YYPOPSTACK (1);
    }
#ifndef yyoverflow
  if (yyss != yyssa)
    YYSTACK_FREE (yyss);
#endif
#if YYERROR_VERBOSE
  if (yymsg != yymsgbuf)
    YYSTACK_FREE (yymsg);
#endif
  /* Make sure YYID is used.  */
  return YYID (yyresult);
}


#line 739 "parser.y"


void
yyerror(const char *s)
{
    error(s);
}

static char *
import_name(sk)
    statement_kind_t sk;
{
    switch (sk)
    {
      case skImport:
	return "Import";
      case skSImport:
	return "SImport";
      case skUImport:
	return "UImport";
      case skIImport:
	return "IImport";
      case skDImport:
	return "DImport";
      default:
	fatal("import_name(%d): not import statement", (int) sk);
	/*NOTREACHED*/
        return strNULL;
    }
}

