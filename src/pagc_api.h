/* pagc_api.h

This file is the common header file for PAGC internal routines

Prototype 20H10 (This file was written by Walter Sinclair).

Copyright (c) 2001-2012 Walter Bruce Sinclair

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

#ifndef PGC_H
#define PGC_H

#define BUILD_API

#include <postgres.h>

#ifdef DEBUG
#define DBG(format, arg...) elog(NOTICE, format, ##arg)
#else
#define DBG(format, arg...) ((void)0)
#endif

#include "pagc_tools.h"

#ifndef BUILD_API
#include "pagc_common.h"

#ifdef MINGW32
#include <windows.h>
#endif

#ifdef ENABLE_THREADED
#ifdef HAVE_PTHREAD
#include <pthread.h>
#endif
#endif

#else

#define SENTINEL '\0'
#define BLANK_STRING(STR) (*(STR) = SENTINEL)
#define MAXSTRLEN 256

/* boolean */
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define ERR_FAIL (-2)
#define FAIL (-1)
#define BOTH 2

typedef int SYMB;
typedef double DS_Score_t;
typedef void *DS_Handle;

#endif

#include <math.h>
#ifndef BUILD_API
#include "ds.h"

#define THREE_SOURCE_IDS

#ifdef WITH_ALT_LEFT_RIGHT
#define CUR_PAGC_VER 41
#else
#define CUR_PAGC_VER 40
#endif
#endif

#define USE_METERS
#define MAX_ATT_FLDS 4
#define MAX_REDIRECTS 6
#define COMMA ','
#define NEITHER 0
#define LEFT (-1)
#define RIGHT 1
#define OCCUPANCY_MULTIPLE 16
#define EXACT_MICRO_MATCH 32
#define EXACT_MACRO_MATCH 64
#define MACRO_THRESHOLD_MATCH 128
#define EPSILON 0
#define MAXPHRASE 10
#define LANDMARK_ARRAY_WIDTH (10 + MAXPHRASE)
#define MAXFLDLEN MAXSTRLEN
#define MAX_REC_SPACE 262144
#define MAX_SCHEMAS 6
#define MAX_ERRORS 512

/* input symbols */
#define NUMBER 0
#define WORD 1
#define TYPE 2

#define ROAD 6
#define STOPWORD 7

#define DASH 9

#define AMPERS 13

#define ORD 15

#define SINGLE 18
#define BUILDH 19
#define MILE 20
#define DOUBLE 21
#define DIRECT 22
#define MIXED 23
#define BUILDT 24
#define FRACT 25
#define PCT 26
#define PCH 27
#define QUINT 28
#define QUAD 29
#define MAXINSYM (QUAD + 1)

/* output symbols */
#define BLDNG 0
#define HOUSE 1
#define PREDIR 2
#define QUALIF 3
#define PRETYP 4
#define STREET 5
#define SUFTYP 6
#define SUFDIR 7
#define RR 8
#define UNKNWN 9
#define CITY 10
#define PROV 11
#define NATION 12
#define POSTAL 13
#define BOXH 14
#define BOXT 15
#define UNITH 16
#define UNITT 17
#define MAXOUTSYM (UNITT + 1)
#define NEEDHEAD BOXH

/* Redefinitions in a landmarks context for collecting standardization output. */
#define FEATNAME 0
#define FEATTYPE 8
#define FEATAREA 9
#define FEAT_L 7
#define FEAT_T 8
#define FEAT_A 9

/* comparison types */
#define NO_COMPARISON 0
#define CHAR_SINGLE 1
#define POSTAL_SINGLE 2
#define NUMBER_SINGLE 3
#define CHAR_LEFT_RIGHT 4
#define POSTAL_LEFT_RIGHT 5
#define POSTAL_SPLIT 6
#define NUMBER_INTERVAL 7
#define NUMBER_INTERVAL_LEFT_RIGHT 8
#define POSTAL_LEFT_RIGHT_SPLIT 9
#define CHAR_ALT 10 /* for alternate names */
#ifdef WITH_ALT_LEFT_RIGHT
#define CHAR_ALT_LEFT_RIGHT 11 /* for alternate names */
#endif

#define ERR_READ (-1)
#define OK_READ 0
#define GOOD_READ 1
#define MAX_EDIT_DIST 2
#define US_FULL_CODE_LEN 10
#define US_PART_CODE_LEN 5
#define SXCODELEN 4
#define DEGREES_TO_RADIANS .0174532925199432958
#define DOUBLE_PI 6.2831853071795864769
#define PI 3.14159265358979323846
#define HALF_PI 1.57079632679489661923

#ifdef USE_METERS
#define EARTH_RADIUS 6378000.
#endif

#ifndef BUILD_API
/* Schema and feature flags. */

typedef unsigned int PAGC_FLAG_T;

#define REVERSE_GEO 0x00000001u
#define ENABLE_PSEUDO 0x00000008u /* allows pseudo edit of reference (FLPSEUD in schema) */
#define ENABLE_CROSS 0x00000010u  /* schema: XSTREET with fields */
#define ENABLE_ALT 0x00000020u
#define ENABLE_LAND 0x00000040u        /* denote presence of Feature Name field */
#define APPEND 0x00000100u             /* internal flag for APPEND builds */
#define HAVE_OCCUPANCY 0x00000400u     /* schema: OCCUP1 or OCCUP2 with fields */
#define CONCURRENT_PRIVATE 0x00002000u /* schema: FLCONPR */
#define NO_STOP_ON_EXACT 0x00004000u   /* schema: FLNOSEX */
#define CAN_THREAD 0x00008000u
#define HAVE_OFFICIAL_STREET 0x00020000u /* schema: FLOFFST */
#define HAVE_SOURCE_ID 0x00040000u       /* schema: SOURCEID with field */
#define HAVE_FEAT_TYPE 0x00080000u       /* denote presence of Feature Type field */
#define HAVE_SUBDISTRICT 0x00100000u     /* denote presence of Feature Area field */

#ifdef THREE_SOURCE_IDS
#define HAVE_SOURCE_ID_B 0x00200000u /* schema : SOURCEID_B with field */
#define HAVE_SOURCE_ID_C 0x00400000u /* schema : SOURCEID_C with field */
#endif
#endif
/* error records */

typedef struct err_rec {
	int is_fatal;                /* is this a fatal error ? */
	char content_buf[MAXSTRLEN]; /* storage for message */
} ERR_REC;

typedef struct err_param {
	int last_err;
	int first_err;
	int next_fatal;
	ERR_REC err_array[MAX_ERRORS];
	char *error_buf;
	FILE *stream; /* stream for log file */
} ERR_PARAM;

/*===================================================================
			  STANDARDIZATION
===================================================================*/
typedef int NODE;
typedef int DEFDEF;

#define MAXTEXT MAXSTRLEN

#define FIRST_LEX_POS 0
#define RIGHT_COMPRESS STOPWORD
#define LEFT_COMPRESS WORD

/* weight names */
#define LOW 3
#define LOW_MEDIUM 6
#define MEDIUM 9
#define HIGH_MEDIUM 12
#define HIGH 15
#define EXCELLENT 16
#define PERFECT 17
#define NUMBER_OF_WEIGHTS (PERFECT + 1)

#define MAXDEF 8
#define MAX_STZ 6
#define MAXMORPHS 64
#define MAXLEX 64

/* options for SendFields */
#define PSEUDO_XML 0
#define PSEUDO_CSV 1
#define SCREEN 2
#define NO_FORMAT 3

/* clause/class numbers */
#define MACRO_C 0
#define MICRO_C 1
#define ARC_C 2
#define CIVIC_C 3
#define EXTRA_C 4
#define MAX_CL 5

#define EXTRA_STATE 6

/* start_states */
#define MICRO_B 0
#define MICRO_M 1
#define MACRO 2
#define PREFIX 3
#define EXIT 4

/* tokens
   used in tokenize.c */
#define DFRACT 0
#define DSINGLE 1
#define DDOUBLE 2
#define DWORDT 3
#define DNUMBER 4
#define DMIXED 5
#define DPOSTH 6
#define DPOSTT 7
#define DZIPH 8
#define DZIPT 9
#define DDIRLET 10
#define DORD 11
#define DUNIT 12

/* ================= standardization records ===================*/

/* This structure stores a definition for a lexical entry */
typedef struct def {
	int Order; /* the order in the list */
	SYMB Type; /* the Input symbol */
	int Protect;
	char *Standard; /* The standardization */
	struct def *Next;
} DEF;

/* This stores the data for a lexical entry */
typedef struct entry {
	char *Lookup; /* To match against the input word */
	DEF *DefList; /* list of definitions and outputs for this word */
	struct entry *Next;
} ENTRY;

/* storage for standardization rules */
typedef struct keyword {
	SYMB *Input;  /* List of input symbols */
	SYMB *Output; /* List of output symbols, 1-1 with input */
	SYMB Type;    /* The classification of the rule */
	SYMB Weight;
	int Length; /* The number of symbols */
	int hits;   /* if collecting statistics */
	int best;   /* if collecting statistics */
	int64 rule_id;
	struct keyword *OutputNext;
} KW;

typedef struct lexeme {
	int StartMorph;
	int EndMorph;
	DEF *DefList;
	char Text[MAXTEXT];
} LEXEME;

typedef struct rule_param {
	int num_nodes;
	int rules_read;
	int collect_statistics;
	int total_key_hits;
	int total_best_keys;
	NODE **gamma_matrix;
	SYMB *rule_space;
	KW ***output_link;
	KW *key_space;
} RULE_PARAM;

/* structure used to assemble composite output */
typedef struct seg {
	SYMB sub_sym;     /* Used in forced standardization */
	int Start;        /* the start target position */
	int End;          /* the end position */
	int State;        /* row number of the tran table, used in clausetree */
	DS_Score_t Value; /* the calculated value of the target segment */
	SYMB *Output;     /* the output copied from the rule */
	KW *Key;          /* the rule itself, used in clausetree construction */
} SEG;

/* storage structure for standardization candidates */
typedef struct stz {
	DS_Score_t score; /* standardization score */
	DS_Score_t raw_score;
	KW *build_key;                /* use to collect statistics */
	DEF *definitions[MAXLEX + 1]; /* lexical or input definitions */
	SYMB output[MAXLEX + 1];      /* output tokens */
} STZ;

typedef struct stz_param {
	int stz_list_size;
	int last_stz_output;
	double stz_list_cutoff;
	SEG *segs;
	STZ **stz_array;
} STZ_PARAM;

struct morph {
	int Term;
	int TextLen;
	char Text[MAXTEXT];
	DEFDEF Sym;
};

#define NUM_DEF_BLOCKERS 2

typedef struct stand_param {
	int cur_morph;
	int base_morph;
	int LexNum;
	int analyze_complete;
	int *have_ref_att;
	RULE_PARAM *rules;
	ENTRY **lexicon;
	ENTRY **address_lexicon;
	ENTRY **poi_lexicon;
	ENTRY **gaz_lexicon; /* Triggered when start_state is MACRO. */
	int start_state;     /* Active start_state for this field. */
	ERR_PARAM *errors;
	STZ_PARAM *stz_info; /* Allocated by create_segments(). */
	DEF **default_def;
	DEF **def_block_defs;
	char **standard_fields;
	struct morph morph_array[MAXMORPHS];
	SYMB best_output[MAXLEX + 1];
	SYMB target[MAXLEX + 1]; /* target for Aho-Corasick */
	LEXEME lex_vector[MAXLEX];
	int cur_sym_sel[MAXLEX];   /* currently selected symbol
				   for each lexeme */
	int orig_str_pos[MAXLEX];  /* compression buffer */
	int def_cnt[MAXLEX];       /* number of symbols for each lexeme */
	NODE registry[MAXLEX + 1]; /* Aho-Corasick : offsets to output
					links */
	DEF *best_defs[MAXLEX + 1];
	DEF *def_array[MAXLEX][MAXDEF];    /* the definitions for each
						 lexeme */
	SYMB comp_lex_sym[MAXLEX][MAXDEF]; /* symbols for each lexeme */
} STAND_PARAM;

/* ================ NON-STANDARDIZATION RECORDS ================== */

#ifndef BUILD_API

/* The attribute structure is used to coordinate the schema in the
   reference data with the postal attributes identified by the standardizer
   and which may be used in the user's addresses. */
typedef struct attribute {
	SYMB symbol;
	int comp_type; /* The comparison type used in matching */
	int check_dir; /* TRUE if a non-blank reference field is read */
	int num_redirects;
	DS_Score_t m_weight; /* matching weights */
	DS_Score_t u_weight;
	DS_Field_t ru_fld_idx[MAX_ATT_FLDS];     /* field index for unstandardized
					ref table */
	DS_Field_t rs_fld_idx[MAX_ATT_FLDS];     /* field index for standardized
					ref table */
	DS_Field_t rs_off_fld_idx[MAX_ATT_FLDS]; /* field index for official names in
								       standardized ref table */
	SYMB redirects[MAX_REDIRECTS];           /* reference fields to which this
						 attribute should be redirected */
} ATTRIBUTE;

/* This structure is used to store the information on each reference
record with which we attempt to match the user record */
typedef struct candidate {
	int score_card;
	DS_Entity_t record; /* reference database record number */
	int stz;            /* standardization being used */
	int edit_distance;  /* for use in matching */
	DS_Score_t score;   /* match score */
	PAGC_POINT position;
	int block_face;
	char data[BETA_BUF_SIZE]; /* data for display to user */
} CANDIDATE;

typedef struct int_candidate {
	DS_Entity_t record_A;
	DS_Entity_t record_B;
	int edit_distance_A;
	int edit_distance_B;
	DS_Score_t score;
	PAGC_POINT position;
	int stz_A;
	int stz_B;
	char cur_cand_data_A[BETA_BUF_SIZE];
	char cur_cand_data_B[BETA_BUF_SIZE];
} INT_CANDIDATE;
#endif

/* ================== global record =================== */

typedef struct pagc_global {
	int log_init;
	RULE_PARAM *rules;
	DEF **default_def;
	DEF *def_block_defs[NUM_DEF_BLOCKERS];
	ENTRY **addr_lexicon;
	ENTRY **poi_lexicon;
	ENTRY **gaz_lexicon; /* Gazetteer lexicon for MACRO start state. */
	DS_Handle _file_sys;
	ERR_PARAM *process_errors;
} PAGC_GLOBAL;

#ifndef BUILD_API
typedef void *RECOGNIZER_HANDLE;

/* ============================ main schema record ========================== */

typedef struct schema {
	DS_Score_t match_weight[MAXOUTSYM];   /* match weight for each token employed in the schema */
	DS_Score_t unmatch_weight[MAXOUTSYM]; /* the non-match weight for each */
	DS_Score_t max_score;                 /* the maximum score for address matching */
	DS_Score_t score_range;               /* used in normalizing scores for addresses */
	DS_Score_t starting_cutoff;           /* initial cutoff for candidate elimination */
	DS_Score_t user_cut;                  /* client-supplied cutoff */
	/* intersection scoring */
	DS_Score_t max_x_score;  /* the maximum for intersection matching */
	DS_Score_t max_m_weight; /* used in intersection scoring for the cross street */
	DS_Score_t max_u_weight; /* used in intersection scoring for the cross street */
	DS_Score_t x_m_weight;   /* used in intersection scoring for the cross street */
	DS_Score_t x_u_weight;   /* used in intersection scoring for the cross street */
	DS_Score_t x_range;      /* used for normalizing intersection scores */
	/* Landmark scoring */
	DS_Score_t max_p_score;         /* the maximum for landmark matching */
	DS_Score_t land_words_m_weight; /* for landmark fields */
	DS_Score_t land_words_u_weight; /* for landmark fields */
	DS_Score_t land_type_m_weight;  /* for landmark fields */
	DS_Score_t land_type_u_weight;  /* for landmark fields */
	DS_Score_t land_area_m_weight;  /* for landmark fields */
	DS_Score_t land_area_u_weight;  /* for landmark fields */
	DS_Score_t score_p_range;       /* landmark score normalization */
	DS_Metric_t lat_units;          /* size in meters of a degree of latitude */
	DS_Metric_t lon_units;          /* size in meters of a degree of longitude */
	DS_Coord_t MBR_max_X;           /* Minimal Bounding Rectangle maximum point X coordinate */
	DS_Coord_t MBR_max_Y;           /* MBR maximum point Y coordinate */
	DS_Coord_t MBR_min_X;           /* Minimum point X */
	DS_Coord_t MBR_min_Y;           /* Minimum point Y */
	int pagc_ver;                   /* format version */
	DS_Dim_t shp_typ;               /* Shape type in shapefile - point, arc */
	int both_sides;            /* do arcs have both sides, ie both left and right? -- used for SITE_INTERPOLATE */
	DS_Field_t from_cross_col; /* the from cross street in the reference shapeset (for intersections) */
	DS_Field_t to_cross_col;   /* the to cross street for intersections */
	DS_Field_t alt_street_col; /* alternate name column in reference shapeset */
	/* landmark columns */
	int total_landmark_words;
	DS_Field_t landmark_alpha;
	DS_Field_t landmark_beta;
	DS_Field_t landmark_beta_official;
	DS_Field_t landmark_type_alpha;
	DS_Field_t landmark_type_beta;
	DS_Field_t subdistrict_alpha;
	DS_Field_t subdistrict_beta;
	DS_Field_t occ_field1; /* if HAVE_OCCUPANCY */
	DS_Field_t occ_field2; /* if HAVE_OCCUPANCY */
	/* Geo coordinate columns (used with HAVE_DBF_POSITION). */
	DS_Geo_t typ_geo_cols;
	DS_Field_t num_geo_cols;
	DS_Field_t geo_cols[3];
	DS_Field_t num_official_fields; /* if HAVE_OFFICIAL_STREET, number of fields */
	DS_Field_t source_id_alpha;     /* if HAVE_SOURCE_ID, dbf field */
	DS_Field_t source_id_beta;      /* if HAVE_SOURCE_ID, standard field */
#ifdef THREE_SOURCE_IDS
	DS_Field_t source_id_alpha_b; /* if HAVE_SOURCE_ID_B, dbf field */
	DS_Field_t source_id_beta_b;  /* if HAVE_SOURCE_ID_B, standard field */
	DS_Field_t source_id_alpha_c; /* if HAVE_SOURCE_ID_C, dbf field */
	DS_Field_t source_id_beta_c;  /* if HAVE_SOURCE_ID_C, standard field */
#endif
	int num_atts; /* how many address attributes */
	int have_micros;
	int have_macros;         /* does schema have place state zip attributes? */
	int have_postal;         /* does it have, specifically, a postal attribute ? */
	DS_Entity_t last_number; /* last record number for beta reference */
	int RedirectDir;         /* determine if a redirect of directional attribute is required */
	int RedirectTyp;         /* determine if a redirect of a street type attribute is required */
	int RedirectQual;        /* determine if a redirect of a qualifier attribute is required */
	DS_Field_t number_of_beta_fields;
	int variants;                          /* how many appends have been made */
	int beta_insert;                       /* are we in read or write mode */
	int little_endian;                     /* is it little or big? */
	int q_depth;                           /* granularity for reverse geocoding */
	PAGC_FLAG_T flags;                     /* bit flags indicating what features are enabled for this schema */
	ATTRIBUTE attributes[MAXOUTSYM];       /* array for address attributes */
	ATTRIBUTE *last_att;                   /* address of the last attribute */
	ATTRIBUTE *attribute_index[MAXOUTSYM]; /* an index into the attributes by token */
#ifdef USE_DITTO_FIELD
	/* Allocated field to store last postal code read. */
	char *ditto_field;
#endif
	char *idx_nam[MAX_INDICES]; /* pointers to allocated index names */
	char *beta_table_name;
	DS_Handle _beta_factory;
	RECOGNIZER_HANDLE street_postal_trie;
	RECOGNIZER_HANDLE concat_trie;
	RECOGNIZER_HANDLE landmark_name_trie;
} SCHEMA;

/* ===================== build database control record ============= */

typedef struct bdb_build_param {
	ERR_PARAM *errors;
	SCHEMA *schema;
	DS_Handle _beta_attribute_interface;
	DS_Handle _idx_db[MAX_INDICES];
	DS_Byte_t *shape_buf;
} BDB_BUILD_PARAM;

/* ============ structures for intersection search =========== */

typedef struct x_cand {
	DS_Entity_t beta_rec;
	int reversed;
	int strategy;
	int stz_num;
	int distance;
	DS_Coord_t X;
	DS_Coord_t Y;
	struct x_cand *cluster;
} X_CAND;

typedef struct pair_read {
	DS_Entity_t record_1;
	DS_Entity_t record_2;
	struct pair_read *next;
} PAIR_READ;

typedef struct box_cell {
	X_CAND *splitter;
	PAIR_READ *pair_list;
	struct box_cell *cell_list[4];
} BOX_CELL;

/* ============== structure for recording beta records read ======== */

typedef struct record_read {
	DS_Entity_t row_no;
	int stz;
	struct record_read *left;
	struct record_read *right;
} RECORD_READ;

typedef struct r_r_mgr {
	int current_offset;
	void *base;
	struct r_r_mgr *prev_block;
	struct r_r_mgr *next_block;
} R_R_MGR;

/* Keep schema linkages alive until closure. */
typedef struct schema_db_linkage {
	SCHEMA *linked_schema;
	DS_Handle _linked_beta;
	DS_Handle _linked_idx[MAX_INDICES];
} SCHEMA_DB_LINKAGE;

/* main matching context record */

typedef struct pagc_context {
	SCHEMA *schema;
	ERR_PARAM *errors;
	int num_backlinks; /* keep schema linkages until closure */
	SCHEMA_DB_LINKAGE *schema_backlinks[MAX_SCHEMAS];
	DS_Handle _beta_attribute_interface;
	DS_Handle _idx_db[MAX_INDICES]; /* reader handles */
	int private_errs;
	int numb_cands;
	DS_Entity_t matched_ref_row;
	DS_Entity_t matched_ref_row_B;
	int strategy;
	int next_free;
	int query_begin;
	int concat_reverse; /* use for intersection concat keys */
	int collect_all;
	INT_CANDIDATE **int_cand_list;
	char **street_words;
	char **landmark_words;
	CANDIDATE **cand_list;
	STAND_PARAM *standard_p;
	STAND_PARAM *standard_p_B;
	double seg_length[DS_MAX_VERTICES];
	DS_Score_t cand_list_cutoff;
	DS_Score_t intersection_cutoff;
	R_R_MGR *r_r;
	R_R_MGR *pair_r_r;
	R_R_MGR *box_r_r;
	R_R_MGR *x_cand_r_r;
	RECORD_READ **rec_hash_tab;
	DS_Byte_t *shape_buf;
	char transfer_buf[MAX_TRANSFER_BUF_SIZE];
	BOX_CELL **overlap_buf;
	BOX_CELL *box_root;
} PAGC_CONTEXT;

/* =============== client interface record (not exposed) =========== */

typedef struct client_handle {
	int handle_check;
	int num_contexts;
	int num_schemas;
	PAGC_GLOBAL *global_record;
	FILE *misc_aux_stream;
	STAND_PARAM *misc_stand;
	PAGC_CONTEXT *context_records[MAX_CONTEXTS];
	SCHEMA *schema_records[MAX_SCHEMAS];
} CLIENT_HANDLE;

/* Landmark scoring parameters. */
typedef struct cand_score_params {
	int target_word_cnt;
	int postal_idx; /* which requester field has the postal */
	int city_idx;
	int prov_idx;
	int type_idx;
	int subdistrict_idx;
	int soundex_approx;
	char **words_buf;
	DS_Score_t *word_weights;
} CAND_SCORE_PARAMS;

typedef struct check_macro {
	int in_line_string;
	SYMB last_checked;
	int primary_in_reference[4]; /* Each reference present marks this. */
	int secondary_in_reference[4];
	int action_alt_left;
#ifdef WITH_ALT_LEFT_RIGHT
	int action_alt_right;
#endif
	char field_primary[4][MAXSTRLEN];
	char field_secondary[4][MAXSTRLEN];
	char field_alternate_primary[4][MAXSTRLEN];
	char field_alternate_secondary[4][MAXSTRLEN];
	char unstandard_left[MAXSTRLEN];
	char unstandard_right[MAXSTRLEN];
	char unstandard_alt_left[MAXSTRLEN];
	char unstandard_alt_right[MAXSTRLEN];
	/* These should be in the lexicon consulted for MACRO. */
	const char dummies[4][6];
} CHECK_MACRO;

/* Function prototypes */

/* approx.c */
RECOGNIZER_HANDLE _new_recognizer_(DS_Handle, DS_Index_Link, int, int, const char *, int, ERR_PARAM *);
void _free_recognizer_(RECOGNIZER_HANDLE);
int _insert_recognizer_key_(RECOGNIZER_HANDLE, char *, char *);
int _recognize_approx_(RECOGNIZER_HANDLE, PAGC_CONTEXT *, char *, char *, int, char **, int, int, CAND_SCORE_PARAMS *);

#endif

/* standard.c */
int standardize_field(STAND_PARAM *, char *, int);
void close_stand_context(STAND_PARAM *);
STAND_PARAM *init_stand_context(PAGC_GLOBAL *, ERR_PARAM *, int);
void close_stand_process(PAGC_GLOBAL *);
int init_stand_process(PAGC_GLOBAL *, const char *, const char *, const char *, const char *);

/* tokenize.c */
void initialize_morphs(STAND_PARAM *);
int setup_default_defs(PAGC_GLOBAL *);
void remove_default_defs(PAGC_GLOBAL *);
int process_input(STAND_PARAM *);
int new_morph(STAND_PARAM *, DEFDEF, const char *, int);
void set_term(STAND_PARAM *, int, const char *);

int find_def_type(DEF *, const SYMB *, size_t);

/* export.c */
void stuff_fields(STAND_PARAM *);
void init_output_fields(STAND_PARAM *, int);
int sym_to_field(SYMB);
void send_fields_to_stream(char **, FILE *, int, int);

/* analyze.c */
int install_def_block_table(PAGC_GLOBAL *);
STZ_PARAM *create_segments(ERR_PARAM *);
void destroy_segments(STZ_PARAM *);
int get_next_stz(STAND_PARAM *, int);
double get_stz_downgrade(STAND_PARAM *, int);
int evaluator(STAND_PARAM *);
void output_raw_elements(STAND_PARAM *, ERR_PARAM *);

/* gamma.c */
void refresh_transducer(NODE *, const SYMB *, NODE **);
int is_input_symbol(SYMB);
int is_output_symbol(SYMB);
RULE_PARAM *create_rules(const char *, PAGC_GLOBAL *);
void destroy_rules(RULE_PARAM *);
#ifdef BUILD_API
int output_rule_statistics(RULE_PARAM *, ERR_PARAM *);
#else
int output_rule_statistics(RULE_PARAM *, ERR_PARAM *, char *, DS_Handle);
#endif

/* lexicon.c */
ENTRY **create_lexicon(PAGC_GLOBAL *, const char *, const char *);
void destroy_lexicon(ENTRY **);
void destroy_def_list(DEF *);
ENTRY *find_entry(ENTRY **, const char *);
DEF *create_def(SYMB, char *, int, int, ERR_PARAM *);

/* err_param.c */
ERR_PARAM *init_errors(PAGC_GLOBAL *, const char *);
void close_errors(ERR_PARAM *);
int empty_errors(ERR_PARAM *, int *, char *);
void register_error(ERR_PARAM *);
void pagc_error(ERR_PARAM *, const char *fmt, ...) pg_attribute_printf(2, 3);
void send_fields_to_error(ERR_PARAM *, char **);

/* util.c */

FILE *open_aux_file(PAGC_GLOBAL *, const char *);

#ifndef BUILD_API

/* candform.c */
int sads_format_standard_fields(STAND_PARAM *, int, char *);
void fetch_standard_headers(char *);
#ifdef THREE_SOURCE_IDS
int sads_format_candidate(PAGC_CONTEXT *, DS_Entity_t, int, char *, int, int, int, int *, char *, char *, char *);
#else
int sads_format_candidate(PAGC_CONTEXT *, DS_Entity_t, int, char *, int, int, int, int *, char *);
#endif
void cand_header_list(PAGC_CONTEXT *, int, char *);
int ols_format_candidate(PAGC_CONTEXT *, DS_Entity_t, int, char *, char *, int, int, int *);

/* init.c */
PAGC_GLOBAL *init_global(int, const char *, const char *, const char *, const char *, const char *, const char *);
void close_global(PAGC_GLOBAL *);
SCHEMA *init_schema(ERR_PARAM *);
int close_schema(SCHEMA *, ERR_PARAM *); /* returns error code */
PAGC_CONTEXT *init_context(PAGC_GLOBAL *, SCHEMA *, ERR_PARAM *, int, const char *);
void close_context(PAGC_CONTEXT *);

/* build.c */
int build_beta(PAGC_GLOBAL *,
	       SCHEMA *,
	       ERR_PARAM *,
	       DS_Handle,
	       DS_Handle,
	       BDB_BUILD_PARAM *,
	       char *,
	       char *,
	       DS_Entity_t,
	       DS_Entity_t);

/* collect.c */
int match_address(PAGC_CONTEXT *, char *, char *, int, int);
int match_landmark(PAGC_CONTEXT *, char *, char *, char *, char *, int);
int save_candidate(PAGC_CONTEXT *, DS_Entity_t, int, DS_Score_t, int, int, char *);
int match_intersection(PAGC_CONTEXT *, char *, char *, char *, char *, int);
int save_intersection_candidate(PAGC_CONTEXT *,
				DS_Entity_t,
				DS_Entity_t,
				int,
				int,
				int,
				int,
				DS_Score_t,
				DS_Coord_t,
				DS_Coord_t);

/* geocode.c */
DS_Entity_t locate_incident_arcs(PAGC_CONTEXT *, DS_Entity_t, int, int);
DS_Score_t score_arc_direction(PAGC_CONTEXT *, DS_Entity_t, PAGC_POINT *, DS_Angular_t);
int geocode_address_candidate(PAGC_CONTEXT *, PAGC_POINT *, int, int *, DS_Metric_t);
int geocode_intersection_candidate(PAGC_CONTEXT *, PAGC_POINT *, int);
int geocode_landmark_candidate(PAGC_CONTEXT *, PAGC_POINT *, int);
DS_Metric_t pyth_dist2(SCHEMA *, DS_Coord_t *, DS_Coord_t *, DS_Coord_t *, DS_Coord_t *);
DS_Metric_t degree_dist(DS_Metric_t, DS_Coord_t, DS_Coord_t);
int collect_incident_arcs(PAGC_CONTEXT *, int, int, int);

/* score.c */
int read_score_stand(PAGC_CONTEXT *, DS_Score_t *, char **, DS_Entity_t, int, int *);
int read_score_stand_land(PAGC_CONTEXT *, DS_Score_t *, char **, DS_Entity_t, int *, CAND_SCORE_PARAMS *);
int resolve_range_direction(int *, int *, int, int, int, int);
DS_Score_t interpolate_weight(DS_Score_t, DS_Score_t, DS_Score_t);
int match_number_interval_left_right(int, int, int, int, int, int);
DS_Score_t normalize_score(SCHEMA *, DS_Score_t);
DS_Score_t normalize_landmark_score(SCHEMA *, DS_Score_t);
DS_Score_t max_context_score(PAGC_CONTEXT *);

/* make_sch.c */
void get_weight_pair(SCHEMA *, ATTRIBUTE *);
int build_ref_schema(SCHEMA *, DS_Handle, ERR_PARAM *, DS_Handle, const char *, PAGC_FLAG_T);
ATTRIBUTE *get_att_by_symbol(SCHEMA *, SYMB);
int is_official(SCHEMA *, SYMB);

/* restore.c */
int restore_build_state(PAGC_GLOBAL *, SCHEMA *, const char *, int);
int save_build_state(SCHEMA *, const char *, ERR_PARAM *, DS_Handle);

/* shapeset.c */
int open_alpha_for_build(DS_Handle *,
			 DS_Handle *,
			 DS_Handle *,
			 DS_Handle,
			 const char *,
			 const char *,
			 char **,
			 ERR_PARAM *);
void close_alpha(DS_Handle *, DS_Handle *, DS_Handle *, ERR_PARAM *);
int open_positioning(SCHEMA *, DS_Handle *, char *, DS_Handle, ERR_PARAM *);
void set_feature_shape_type(SCHEMA *);
int set_matching_units(SCHEMA *);
void update_mbr(SCHEMA *, DS_Handle);

/* index.c */
BDB_BUILD_PARAM *open_build_db(SCHEMA *, ERR_PARAM *);
void close_build_db(BDB_BUILD_PARAM *);
int open_context_db(PAGC_CONTEXT *, SCHEMA *, ERR_PARAM *);
void close_context_db(PAGC_CONTEXT *);
int open_schema_db(SCHEMA *, ERR_PARAM *, DS_Handle, const char *, int);
int close_schema_db(SCHEMA *, ERR_PARAM *);
int create_schema_indices(SCHEMA *, ERR_PARAM *);
int open_index(SCHEMA *, ERR_PARAM *, DS_Index_Link, int);

/* indexput.c */
int insert_key(BDB_BUILD_PARAM *, DS_Index_Link, char *, DS_Entity_t, char *);
int insert_concat_key(BDB_BUILD_PARAM *, DS_Index_Link, char *, DS_Entity_t, int, PAGC_POINT *, char *);
int insert_attribute_point(SCHEMA *, BDB_BUILD_PARAM *, DS_Handle, DS_Entity_t, DS_Entity_t, ERR_PARAM *);
int insert_shape(SCHEMA *,
		 BDB_BUILD_PARAM *,
		 DS_Handle,
		 DS_Entity_t,
		 DS_Entity_t,
		 ERR_PARAM *err_p,
		 PAGC_POINT *,
		 PAGC_POINT *);

/* indexget.c */
int fetch_shape(PAGC_CONTEXT *, DS_Entity_t, int *, DS_Coord_t **, DS_Coord_t **);
int register_candidate(PAGC_CONTEXT *, char **, DS_Index_Link, int, char *, int, CAND_SCORE_PARAMS *);
int read_arc_endpoints(PAGC_CONTEXT *, DS_Entity_t, PAGC_POINT *, PAGC_POINT *);
DS_Entity_t find_arcs_by_point(PAGC_CONTEXT *, DS_Entity_t, PAGC_POINT *, DS_Angular_t);
int print_beta_text(PAGC_CONTEXT *);
int print_index_text(PAGC_CONTEXT *, DS_Index_Link);
int print_shape_index(PAGC_CONTEXT *, DS_Index_Link);
int calc_landmark_word_weights(PAGC_CONTEXT *, int, int *, DS_Score_t *);

/* alpharef.c */
int read_alpha_house(DS_Handle, DS_Entity_t, DS_Field_t, int);
int extract_house(const char *, int);
int read_unstandardized(SCHEMA *,
			DS_Handle,
			DS_Entity_t,
			int *,
			int *,
			int *,
			char *,
			CHECK_MACRO *,
			char *,
			char **,
			DS_Field_t *,
			int *,
			ERR_PARAM *);

/* makebeta.c */
int init_standardized_table(SCHEMA *, ERR_PARAM *);
int soundex_street_words(char *, char **);
int write_standardized(SCHEMA *,
		       BDB_BUILD_PARAM *,
		       char **,
		       char **,
		       CHECK_MACRO *,
		       int,
		       int *,
		       char *,
		       char *,
		       char *,
		       DS_Entity_t,
		       int);
void do_left_saves(char **, char *, char *, char *, int);
int index_cross_streets(SCHEMA *,
			BDB_BUILD_PARAM *,
			char **,
			char **,
			DS_Handle,
			DS_Entity_t,
			DS_Entity_t,
			STAND_PARAM *,
			PAGC_POINT *,
			PAGC_POINT *,
			ERR_PARAM *);
int write_occupancy_only(SCHEMA *, DS_Handle, char **, DS_Entity_t);
/* Standardize alternate city names. */
#ifdef WITH_ALT_LEFT_RIGHT
int write_alt_macro_only(SCHEMA *, DS_Handle, char **, int, DS_Entity_t);
#else
int write_alt_macro_only(SCHEMA *, DS_Handle, char **, DS_Entity_t);
#endif
/* Standardize and write landmark names. */
int write_landmark_name_only(SCHEMA *, BDB_BUILD_PARAM *, char **, char **, char **, DS_Entity_t, ERR_PARAM *);
int tokenize_landmark_words(char *, char **);

#endif

#define IS_BLANK(str) (*(str) == SENTINEL)
#define SPACE 0x20
#define CLIENT_ERR(err) ((err)->next_fatal = FALSE)

static inline void
pagc_log_oom(ERR_PARAM *err_p)
{ pagc_error(err_p, "Insufficient Memory"); }

static inline void *
pagc_alloc(size_t size, ERR_PARAM *err_p)
{
	void *ptr = malloc(size);

	if (!ptr)
		pagc_log_oom(err_p);
	return ptr;
}

static inline void *
pagc_calloc(size_t count, size_t size, ERR_PARAM *err_p)
{
	void *ptr = calloc(count, size);

	if (!ptr)
		pagc_log_oom(err_p);
	return ptr;
}

static inline char *
pagc_strdup(const char *src, ERR_PARAM *err_p)
{
	size_t len = strlen(src) + 1;
	char *copy = pagc_alloc(len, err_p);

	if (copy)
		memcpy(copy, src, len);
	return copy;
}

static inline void
pagc_free_2d(void *matrix, int rows)
{
	void **data = matrix;
	int i;

	if (!data)
		return;
	for (i = 0; i < rows; i++)
		free(data[i]);
	free(data);
}

static inline void *
pagc_calloc_2d(int rows, size_t cols, size_t size, ERR_PARAM *err_p)
{
	void **data = pagc_calloc(rows, sizeof(*data), err_p);
	int i;

	if (!data)
		return NULL;
	for (i = 0; i < rows; i++)
	{
		data[i] = pagc_calloc(cols, size, err_p);
		if (!data[i])
		{
			pagc_free_2d(data, i);
			return NULL;
		}
	}
	return data;
}

#ifndef BUILD_API
static inline FILE *
pagc_open_allocated_file(const char *ext, const char *name, const char *mode, DS_Handle ds_sys, ERR_PARAM *err_p)
{
	char *path = ds_alloc_file_name(ds_sys, name, ext);
	FILE *fp;

	if (!path)
		return NULL;
	fp = fopen(path, mode);
	if (!fp)
		pagc_error(err_p, "\nCan't open: %s\n", path);
	free(path);
	return fp;
}
#endif

#define RNF_SENTINEL '_'
/* An initial space also marks a blank field. */
#define IS_ALPHA_STR_SENTINEL(v) (*(v) == SENTINEL || *(v) == RNF_SENTINEL || *(v) == SPACE)

#define R_ERR .00001
#define IS_DOUBLE_EQUAL(x, y) (fabs((x) - (y)) <= R_ERR)
#define IS_DOUBLE_NOT_EQUAL(x, y) (fabs((x) - (y)) > R_ERR)
#define IS_DOUBLE_LESS(x, y) ((x) - (y) < R_ERR)
#define IS_DOUBLE_GREATER(x, y) ((x) - (y) > R_ERR)
#define IS_DOUBLE_LESS_OR_EQUAL(x, y) ((x) - (y) <= R_ERR)
#define IS_DOUBLE_GREATER_OR_EQUAL(x, y) ((x) - (y) >= R_ERR)

#endif
