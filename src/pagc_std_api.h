
#ifndef PAGC_STD_API_H
#define PAGC_STD_API_H

#define BUILD_API

typedef struct LEXICON_s {
	ENTRY **hash_table;
	ERR_PARAM *err_p;
} LEXICON;

typedef struct RULES_s {
	int ready;
	int rule_number;
	int last_node;
	RULE_PARAM *r_p;
	ERR_PARAM *err_p;
	NODE **Trie;
	SYMB *rule_end;
	SYMB *r;
} RULES;

typedef struct STANDARDIZER_s {
	PAGC_GLOBAL *pagc_p;
	STAND_PARAM *misc_stand;
	ERR_PARAM *err_p;
} STANDARDIZER;

typedef struct STDADDR_s {
	char *building;
	char *house_num;
	char *predir;
	char *qual;
	char *pretype;
	char *name;
	char *suftype;
	char *sufdir;
	char *ruralroute;
	char *extra;
	char *city;
	char *state;
	char *country;
	char *postcode;
	char *box;
	char *unit;
} STDADDR;

LEXICON *lex_init(ERR_PARAM *err_p);
int lex_add_entry(LEXICON *lex, int seq, char *word, char *stdword, SYMB token);
void lex_free(LEXICON *lex);

RULES *rules_init(ERR_PARAM *err_p);
int rules_add_rule(RULES *rules, int num, const int *rule);
void rules_set_last_rule_id(RULES *rules, int64 id);
int rules_ready(RULES *rules);
void rules_free(RULES *rules);

STANDARDIZER *std_init(void);
int std_use_lex(STANDARDIZER *std, LEXICON *lex);
int std_use_gaz(STANDARDIZER *std, LEXICON *gaz);
bool std_gazetteer_has_nation(const STANDARDIZER *std, const char *nation);
int std_use_rules(STANDARDIZER *std, RULES *rules);
int std_ready_standardizer(STANDARDIZER *std);
void std_free(STANDARDIZER *std);

/* Standardize caller-supplied micro and macro text. */
STDADDR *std_standardize_mm(STANDARDIZER *std, char *micro, char *macro, int options);

/* Standardize explicit address components; city/state/postcode/country are optional. */
STDADDR *std_standardize(STANDARDIZER *std,
			 char *address,
			 const char *city,
			 const char *state,
			 const char *postcode,
			 const char *country,
			 int options);

void stdaddr_free(STDADDR *stdaddr);
void print_stdaddr(STDADDR *result);

#endif
