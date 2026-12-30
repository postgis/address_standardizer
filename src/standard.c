/* standard.c

interface for the standardizer

Prototype 7H08 (This file was written by Walter Sinclair).

This file is part of PAGC.

Copyright (c) 2009 Walter Bruce Sinclair
Copyright (c) 2026 Darafei Praliaskouski <me@komzpa.net>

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

#undef DEBUG

#include "postgres.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>
#ifndef PAGC_STANDALONE
#include "mb/pg_wchar.h"
#include "tsearch/ts_locale.h"
#endif
#include "pagc_api.h"
#ifdef BUILD_API
#include "pagc_std_api.h"
#endif

#define GAZ_LEXICON

/* local prototypes */
static int close_stand_field(STAND_PARAM *);
static int scan_string(STAND_PARAM *, char *);
static char *scan_next(STAND_PARAM *, char *);

static int
character_length(const char *character)
{
#ifndef PAGC_STANDALONE
	return pg_mblen_unbounded(character);
#else
	mbstate_t state;
	size_t length;
	wchar_t wide_character;

	memset(&state, 0, sizeof(state));
	length = mbrtowc(&wide_character, character, MB_CUR_MAX, &state);
	if ((length == (size_t)-1) || (length == (size_t)-2) || (length == 0))
	{
		return 1;
	}
	return (int)length;
#endif
}

static int
is_alphabetic_character(const char *character)
{
	unsigned char first_byte = (unsigned char)*character;

	if (first_byte < 0x80)
	{
		return isalpha(first_byte);
	}
#ifndef PAGC_STANDALONE
	if (GetDatabaseEncoding() == PG_LATIN1)
	{
		/* Keep the Portuguese subset used by the BR data independent of
		 * LC_CTYPE in single-byte LATIN1 databases. */
		return (first_byte == 0xAA) || (first_byte == 0xBA) || ((first_byte >= 0xC0) && (first_byte <= 0xD6)) ||
		       ((first_byte >= 0xD8) && (first_byte <= 0xDE)) ||
		       ((first_byte >= 0xE0) && (first_byte <= 0xF6)) || ((first_byte >= 0xF8) && (first_byte <= 0xFE));
	}
	if (GetDatabaseEncoding() == PG_UTF8)
	{
		int length = character_length(character);
		pg_wchar codepoint;

		if (!pg_utf8_islegal((const unsigned char *)character, length))
		{
			return FALSE;
		}
		codepoint = utf8_to_unicode((const unsigned char *)character);
		/* PostgreSQL 14 has no locale-independent Unicode category API.
		 * Recognize the Latin ranges used by the BR data before consulting
		 * LC_CTYPE, so Portuguese input works even in a C-locale database. */
		if ((codepoint == 0x00AA) || (codepoint == 0x00BA) ||
		    ((codepoint >= 0x00C0) && (codepoint <= 0x00D6)) ||
		    ((codepoint >= 0x00D8) && (codepoint <= 0x00DE)) ||
		    ((codepoint >= 0x00E0) && (codepoint <= 0x00F6)) ||
		    ((codepoint >= 0x00F8) && (codepoint <= 0x00FE)))
		{
			return TRUE;
		}
	}
	/* PostgreSQL classifies a complete character in the database encoding and
	 * locale for scripts not covered by the portable Latin fast path. */
	return t_isalpha_unbounded(character);
#else
	{
		mbstate_t state;
		size_t length;
		wchar_t wide_character;

		memset(&state, 0, sizeof(state));
		length = mbrtowc(&wide_character, character, MB_CUR_MAX, &state);
		return (length != (size_t)-1) && (length != (size_t)-2) && (length != 0) && iswalpha(wide_character);
	}
#endif
}

/* Treat the Unicode right single quotation mark like the ASCII apostrophe
 * used by the lexicon (for example, Dias d’Ávila). */
static int
is_apostrophe(const char *character)
{
	if ((unsigned char)character[0] == '\'')
		return TRUE;
#ifndef PAGC_STANDALONE
	return GetDatabaseEncoding() == PG_UTF8 && (unsigned char)character[0] == 0xE2 &&
	       (unsigned char)character[1] == 0x80 && (unsigned char)character[2] == 0x99;
#else
	return FALSE;
#endif
}

static int
is_combining_mark(const char *character)
{
	unsigned char first_byte = (unsigned char)*character;
	unsigned int codepoint;

	if (first_byte < 0x80)
	{
		return FALSE;
	}
#ifndef PAGC_STANDALONE
	if (GetDatabaseEncoding() != PG_UTF8)
	{
		return FALSE;
	}
	{
		int length = character_length(character);

		if (!pg_utf8_islegal((const unsigned char *)character, length))
		{
			return FALSE;
		}
	}
	codepoint = utf8_to_unicode((const unsigned char *)character);
#else
	{
		mbstate_t state;
		size_t length;
		wchar_t wide_character;

		memset(&state, 0, sizeof(state));
		length = mbrtowc(&wide_character, character, MB_CUR_MAX, &state);
		if ((length == (size_t)-1) || (length == (size_t)-2) || (length == 0))
		{
			return FALSE;
		}
		codepoint = (unsigned int)wide_character;
	}
#endif
	return ((codepoint >= 0x0300) && (codepoint <= 0x036F)) || ((codepoint >= 0x1AB0) && (codepoint <= 0x1AFF)) ||
	       ((codepoint >= 0x1DC0) && (codepoint <= 0x1DFF)) || ((codepoint >= 0x20D0) && (codepoint <= 0x20FF)) ||
	       ((codepoint >= 0xFE20) && (codepoint <= 0xFE2F));
}

#define NO_STANDARDIZATION_PREFIX "std_standardize_mm: No standardization of "
#define MAX_STANDARDIZATION_ERROR_INPUT ((int)(MAXSTRLEN - sizeof(NO_STANDARDIZATION_PREFIX) - 1))

/* Scan input string into morphemes using client_start_state and evaluate it. */
int
standardize_field(STAND_PARAM *stand, char *in_str, int client_start_state)
{
	/* Select address, POI, or (for MACRO) gazetteer lexicon based on start state. */
	stand->lexicon = stand->address_lexicon;
	if (client_start_state > EXTRA_STATE)
	{
		stand->lexicon = stand->poi_lexicon;
	}
#ifdef GAZ_LEXICON
	else
	{
		if (client_start_state == MACRO)
		{
			stand->lexicon = stand->gaz_lexicon;
		}
	}
#endif
	stand->start_state = client_start_state;
	stand->LexNum = 0;
	if (stand->stz_info)
	{
		stand->stz_info->stz_list_size = 0;
		stand->stz_info->last_stz_output = FAIL;
	}
	initialize_morphs(stand);
	if (!scan_string(stand, in_str))
	{
		return FALSE;
	}
	return close_stand_field(stand);
}

static int
scan_string(STAND_PARAM *stand, char *in_str)
{
	char *src = in_str;
	while (TRUE)
	{
		char a = *src;
		/* Process scanned tokens when input ends. */
		if (a == SENTINEL)
		{
			return process_input(stand);
		}
		/* Gather sequences into tokens. */
		src = scan_next(stand, src);
		if (src == NULL)
		{
			break;
		}
	}
	return FALSE;
}

static char *
scan_token_too_long(STAND_PARAM *stand)
{
	CLIENT_ERR(stand->errors);
	pagc_error(stand->errors, "_Scan_Next_: Token exceeds maximum length");
	return NULL;
}

static char *
scan_span(STAND_PARAM *stand, char *start, char *end, DEFDEF token)
{
	char buf[MAXSTRLEN];
	size_t length = end - start;

	if (length >= sizeof(buf))
		return scan_token_too_long(stand);
	memcpy(buf, start, length);
	buf[length] = SENTINEL;
	return new_morph(stand, token, buf, (int)length) ? end : NULL;
}

static int
scan_is_fraction(char numerator, char denominator)
{
	/* The scanner recognizes these fractions by the last numerator digit. */
	return (denominator == '2' && numerator == '1') ||
	       (denominator == '3' && (numerator == '1' || numerator == '2')) ||
	       (denominator == '4' && (numerator == '1' || numerator == '3'));
}

static int
scan_is_ordinal(const char *number, const char *suffix)
{
	char last_digit = suffix[-1];
	int teen_ending = suffix - number > 1 && suffix[-2] == '1';

	switch (suffix[0])
	{
	case 's':
	case 'S':
		return last_digit == '1' && !teen_ending && (suffix[1] == 't' || suffix[1] == 'T');
	case 'n':
	case 'N':
		return last_digit == '2' && !teen_ending && (suffix[1] == 'd' || suffix[1] == 'D');
	case 'r':
	case 'R':
		return last_digit == '3' && !teen_ending && (suffix[1] == 'd' || suffix[1] == 'D');
	case 't':
	case 'T':
		return (suffix[1] == 'h' || suffix[1] == 'H') &&
		       (teen_ending || (last_digit != '1' && last_digit != '2' && last_digit != '3'));
	default:
		return FALSE;
	}
}

static char *
scan_number(STAND_PARAM *stand, char *input)
{
	char *end = input;

	do
	{
		if (end - input == MAXSTRLEN - 1)
			return scan_token_too_long(stand);
		end++;
	} while (isdigit((unsigned char)*end));

	if (*end == '/' && scan_is_fraction(end[-1], end[1]))
		return scan_span(stand, input, end + 2, DFRACT);
	if (scan_is_ordinal(input, end))
		return scan_span(stand, input, end + 2, DORD);
	return scan_span(stand, input, end, DNUMBER);
}

static char *
scan_word(STAND_PARAM *stand, char *input)
{
	char buf[MAXSTRLEN];
	char *src = input;
	size_t length = 0;
	int character_count = 0;
	DEFDEF token;

	while (is_alphabetic_character(src) || is_combining_mark(src) || is_apostrophe(src))
	{
		int apostrophe = is_apostrophe(src);
		int combining_mark = is_combining_mark(src);
		int width;
		if (apostrophe)
			width = *src == '\'' ? 1 : 3;
		else
			width = character_length(src);

		/* Reserve space for the input bytes before normalizing an apostrophe. */
		if (length + (size_t)width >= sizeof(buf))
			return scan_token_too_long(stand);
		if (apostrophe)
		{
			buf[length++] = '\'';
		}
		else
		{
			memcpy(buf + length, src, width);
			length += width;
		}
		src += width;
		if (!combining_mark)
			character_count++;
	}

	buf[length] = SENTINEL;
	switch (character_count)
	{
	case 1:
		token = DSINGLE;
		break;
	case 2:
		token = DDOUBLE;
		break;
	default:
		token = DWORDT;
		break;
	}
	return new_morph(stand, token, buf, (int)length) ? src : NULL;
}

static char *
scan_next(STAND_PARAM *stand, char *input)
{
	static const char spacers[] = " \\-.)}>_\n\r";
	char a = *input;

	if (a == ',' || a == '\t' || a == ';')
	{
		char terminator[] = {a, SENTINEL};

		set_term(stand, 1, terminator);
		return input + 1;
	}
	if (isdigit((unsigned char)a))
		return scan_number(stand, input);
	if (a == '&')
	{
		char *end = input;

		do
		{
			if (end - input == MAXSTRLEN - 1)
				return scan_token_too_long(stand);
			end++;
		} while (*end == '&');
		return scan_span(stand, input, end, DSINGLE);
	}
	if (a == '#')
		return scan_span(stand, input, input + 1, DSINGLE);
	if (is_alphabetic_character(input) || is_apostrophe(input))
		return scan_word(stand, input);
	if (strchr(spacers, a) != NULL)
	{
		do
		{
			input++;
		} while (*input != SENTINEL && strchr(spacers, *input) != NULL);
		set_term(stand, 2, "");
		return input;
	}
	/* Treat a non-ASCII separator as one complete character. */
	if ((unsigned char)a >= 0x80)
	{
		input += character_length(input);
		set_term(stand, 2, "");
		return input;
	}
	return input + 1;
}

#ifdef BUILD_API

STANDARDIZER *
std_init(void)
{
	STANDARDIZER *std;

	std = (STANDARDIZER *)calloc(1, sizeof(STANDARDIZER));
	if (std == NULL)
		return NULL;

	std->pagc_p = (PAGC_GLOBAL *)calloc(1, sizeof(PAGC_GLOBAL));
	if (std->pagc_p == NULL)
	{
		free(std);
		return NULL;
	}

	std->pagc_p->process_errors = init_errors(std->pagc_p, NULL);
	std->err_p = std->pagc_p->process_errors;

	return std;
}

int
std_use_lex(STANDARDIZER *std, LEXICON *lex)
{
	std->pagc_p->addr_lexicon = lex->hash_table;
	lex->hash_table = NULL;
	lex_free(lex);
	if (!setup_default_defs(std->pagc_p))
		return FALSE;
	return install_def_block_table(std->pagc_p);
}

int
std_use_gaz(STANDARDIZER *std, LEXICON *gaz)
{
	std->pagc_p->gaz_lexicon = gaz->hash_table;
	gaz->hash_table = NULL;
	lex_free(gaz);
	return 0;
}

bool
std_gazetteer_has_nation(const STANDARDIZER *std, const char *nation)
{
	ENTRY *entry;
	DEF *def;

	if (!std || !std->pagc_p || !std->pagc_p->gaz_lexicon || !nation)
		return false;

	entry = find_entry(std->pagc_p->gaz_lexicon, nation);
	if (!entry)
		return false;

	for (def = entry->DefList; def != NULL; def = def->Next)
	{
		if (def->Type == NATION)
			return true;
	}
	return false;
}

int
std_use_rules(STANDARDIZER *std, RULES *rules)
{
	if (!rules->ready)
	{
		pagc_error(std->err_p, "std_use_rules: Rules have not been readied!");
		return 1;
	}
	std->pagc_p->rules = rules->r_p;
	rules->r_p = NULL;
	rules_free(rules);
	return 0;
}

int
std_ready_standardizer(STANDARDIZER *std)
{
	std->misc_stand = init_stand_context(std->pagc_p, std->err_p, 1);

	if (std->misc_stand == NULL)
		return 1;
	return 0;
}

void
std_free(STANDARDIZER *std)
{
	if (std == NULL)
		return;
	DBG("Calling close_stand_process");
	if (std->pagc_p != NULL)
	{
		close_stand_process(std->pagc_p);
		if (std->pagc_p->process_errors != NULL)
		{
			DBG("Calling close_errors");
			close_errors(std->pagc_p->process_errors);
		}
		free(std->pagc_p);
	}
	DBG("Calling close_stand_context");
	close_stand_context(std->misc_stand);
	DBG("Calling free");
	free(std);
}

void
stdaddr_free(STDADDR *stdaddr)
{
	if (!stdaddr)
		return;
	if (stdaddr->building)
		pfree(stdaddr->building);
	if (stdaddr->house_num)
		pfree(stdaddr->house_num);
	if (stdaddr->predir)
		pfree(stdaddr->predir);
	if (stdaddr->qual)
		pfree(stdaddr->qual);
	if (stdaddr->pretype)
		pfree(stdaddr->pretype);
	if (stdaddr->name)
		pfree(stdaddr->name);
	if (stdaddr->suftype)
		pfree(stdaddr->suftype);
	if (stdaddr->sufdir)
		pfree(stdaddr->sufdir);
	if (stdaddr->ruralroute)
		pfree(stdaddr->ruralroute);
	if (stdaddr->extra)
		pfree(stdaddr->extra);
	if (stdaddr->city)
		pfree(stdaddr->city);
	if (stdaddr->state)
		pfree(stdaddr->state);
	if (stdaddr->country)
		pfree(stdaddr->country);
	if (stdaddr->postcode)
		pfree(stdaddr->postcode);
	if (stdaddr->box)
		pfree(stdaddr->box);
	if (stdaddr->unit)
		pfree(stdaddr->unit);
	pfree(stdaddr);
}

static char *
coalesce(char *a, char *b)
{ return a ? a : b; }

void
print_stdaddr(STDADDR *result)
{
	if (result)
	{
		printf("  building: %s\n", coalesce(result->building, ""));
		printf(" house_num: %s\n", coalesce(result->house_num, ""));
		printf("    predir: %s\n", coalesce(result->predir, ""));
		printf("      qual: %s\n", coalesce(result->qual, ""));
		printf("   pretype: %s\n", coalesce(result->pretype, ""));
		printf("      name: %s\n", coalesce(result->name, ""));
		printf("   suftype: %s\n", coalesce(result->suftype, ""));
		printf("    sufdir: %s\n", coalesce(result->sufdir, ""));
		printf("ruralroute: %s\n", coalesce(result->ruralroute, ""));
		printf("     extra: %s\n", coalesce(result->extra, ""));
		printf("      city: %s\n", coalesce(result->city, ""));
		printf("     state: %s\n", coalesce(result->state, ""));
		printf("   country: %s\n", coalesce(result->country, ""));
		printf("  postcode: %s\n", coalesce(result->postcode, ""));
		printf("       box: %s\n", coalesce(result->box, ""));
		printf("      unit: %s\n", coalesce(result->unit, ""));
	}
}

/* Replace one STDADDR field with a caller-supplied structured component. */
static void
replace_stdaddr_component(char **field, const char *value)
{
	if (!field)
		return;

	if (*field)
	{
		pfree(*field);
		*field = NULL;
	}

	if (value && value[0] != '\0')
		*field = pstrdup(value);
}

/*
 * The string-based analyzer can collapse a supplied state into the city slot
 * when there is no city component. When callers provide structured city/state/
 * postcode/country pieces, restore those values onto the final STDADDR.
 */
static void
apply_component_values_to_stdaddr(STDADDR *stdaddr,
				  const char *city,
				  const char *state,
				  const char *postcode,
				  const char *country)
{
	if (!stdaddr)
		return;

	if ((!city || city[0] == '\0') && state && state[0] != '\0' && (!stdaddr->state || stdaddr->state[0] == '\0'))
	{
		if (stdaddr->city && stdaddr->city[0] != '\0')
		{
			stdaddr->state = stdaddr->city;
			stdaddr->city = NULL;
		}
		else
		{
			stdaddr->state = pstrdup(state);
		}
	}

	if (postcode && postcode[0] != '\0')
		replace_stdaddr_component(&stdaddr->postcode, postcode);

	if (country && country[0] != '\0')
		replace_stdaddr_component(&stdaddr->country, country);
}

/*
 * String-based standardization entry point. Callers provide the already split
 * micro and macro text that the analyzer consumes as MACRO then MICRO_M.
 */
STDADDR *
std_standardize_mm(STANDARDIZER *std, char *micro, char *macro, int options)
{
	STAND_PARAM *stand_address;
	STDADDR *stdaddr;
	int err;

	stand_address = std->misc_stand;
	if (stand_address == NULL)
		return NULL;

	stand_address->LexNum = 0;
	if (stand_address->stz_info)
	{
		stand_address->stz_info->stz_list_size = 0;
		stand_address->stz_info->last_stz_output = FAIL;
	}

	if (!micro || IS_BLANK(micro))
	{
		pagc_error(std->err_p, "std_standardize_mm: micro attribute to standardize!");
		return NULL;
	}

	init_output_fields(stand_address, BOTH);
	if (macro && macro[0] != '\0')
	{
		err = standardize_field(stand_address, macro, MACRO);
		if (!err)
		{
			pagc_error(
			    std->err_p, NO_STANDARDIZATION_PREFIX "%.*s!", MAX_STANDARDIZATION_ERROR_INPUT, macro);
			return NULL;
		}

		if ((unsigned)options & 1U)
		{
			printf("After standardize_field for macro:\n");
			output_raw_elements(stand_address, NULL);
			send_fields_to_stream(stand_address->standard_fields, NULL, 0, 0);
		}
	}

	err = standardize_field(stand_address, micro, MICRO_M);
	if (!err)
	{
		pagc_error(std->err_p, NO_STANDARDIZATION_PREFIX "%.*s!", MAX_STANDARDIZATION_ERROR_INPUT, micro);
		return NULL;
	}

	if ((unsigned)options & 1U)
	{
		printf("After standardize_field for micro:\n");
		send_fields_to_stream(stand_address->standard_fields, NULL, 0, 0);
	}

	stdaddr = palloc0(sizeof(STDADDR));

	if (strlen(stand_address->standard_fields[0]))
		stdaddr->building = pstrdup(stand_address->standard_fields[0]);
	if (strlen(stand_address->standard_fields[1]))
		stdaddr->house_num = pstrdup(stand_address->standard_fields[1]);
	if (strlen(stand_address->standard_fields[2]))
		stdaddr->predir = pstrdup(stand_address->standard_fields[2]);
	if (strlen(stand_address->standard_fields[3]))
		stdaddr->qual = pstrdup(stand_address->standard_fields[3]);
	if (strlen(stand_address->standard_fields[4]))
		stdaddr->pretype = pstrdup(stand_address->standard_fields[4]);
	if (strlen(stand_address->standard_fields[5]))
		stdaddr->name = pstrdup(stand_address->standard_fields[5]);
	if (strlen(stand_address->standard_fields[6]))
		stdaddr->suftype = pstrdup(stand_address->standard_fields[6]);
	if (strlen(stand_address->standard_fields[7]))
		stdaddr->sufdir = pstrdup(stand_address->standard_fields[7]);
	if (strlen(stand_address->standard_fields[8]))
		stdaddr->ruralroute = pstrdup(stand_address->standard_fields[8]);
	if (strlen(stand_address->standard_fields[9]))
		stdaddr->extra = pstrdup(stand_address->standard_fields[9]);
	if (strlen(stand_address->standard_fields[10]))
		stdaddr->city = pstrdup(stand_address->standard_fields[10]);
	if (strlen(stand_address->standard_fields[11]))
		stdaddr->state = pstrdup(stand_address->standard_fields[11]);
	if (strlen(stand_address->standard_fields[12]))
		stdaddr->country = pstrdup(stand_address->standard_fields[12]);
	if (strlen(stand_address->standard_fields[13]))
		stdaddr->postcode = pstrdup(stand_address->standard_fields[13]);
	if (strlen(stand_address->standard_fields[14]))
		stdaddr->box = pstrdup(stand_address->standard_fields[14]);
	if (strlen(stand_address->standard_fields[15]))
		stdaddr->unit = pstrdup(stand_address->standard_fields[15]);

	return stdaddr;
}

/*
 * Component-aware entry point. The analyzer still consumes macro text first
 * and micro text second, so this wrapper formats the internal macro input and
 * then reapplies the caller's component split to the resulting STDADDR.
 */
STDADDR *
std_standardize(STANDARDIZER *std,
		char *address,
		const char *city,
		const char *state,
		const char *postcode,
		const char *country,
		int options)
{
	/* Omit country from macro text so ISO codes matching US state
	 * abbreviations (e.g. DE, IN) are not re-tokenized as states;
	 * apply_component_values_to_stdaddr() restores country directly. */
	const char *components[3] = {city, state, postcode};
	char *macro = NULL;
	char *write_ptr;
	STDADDR *stdaddr;
	size_t macro_length = 1;

	for (size_t i = 0; i < lengthof(components); i++)
	{
		if (!components[i] || components[i][0] == '\0')
			continue;

		macro_length += strlen(components[i]) + 1;
	}

	if (macro_length > 1)
	{
		macro = palloc(macro_length);

		write_ptr = macro;
		for (size_t i = 0; i < lengthof(components); i++)
		{
			size_t component_length;

			if (!components[i] || components[i][0] == '\0')
				continue;

			component_length = strlen(components[i]);
			memcpy(write_ptr, components[i], component_length);
			write_ptr += component_length;
			*write_ptr++ = ',';
		}
		*write_ptr = SENTINEL;
	}

	stdaddr = std_standardize_mm(std, address, macro, options);
	if (macro)
		pfree(macro);

	apply_component_values_to_stdaddr(stdaddr, city, state, postcode, country);
	return stdaddr;
}

#else

/* Initialize process-level rules, lexicons, default tokenizer definitions, and def blockers. */
int
init_stand_process(PAGC_GLOBAL *pagc_global,
		   const char *rule_name,
		   const char *lexicon_name,
		   const char *gazetteer_name,
		   const char *featword_name)
{
	pagc_global->rules = create_rules(rule_name, pagc_global);
	if (pagc_global->rules == NULL)
	{
		return FALSE;
	}
	pagc_global->addr_lexicon = create_lexicon(pagc_global, lexicon_name, gazetteer_name);
	if (pagc_global->addr_lexicon == NULL)
	{
		return FALSE;
	}
	pagc_global->poi_lexicon = create_lexicon(pagc_global, featword_name, NULL);
	if (pagc_global->poi_lexicon == NULL)
	{
		return FALSE;
	}
#ifdef GAZ_LEXICON
	/* Separate gazetteer lexicon used when start_state is MACRO. */
	pagc_global->gaz_lexicon = create_lexicon(pagc_global, gazetteer_name, NULL);
	if (pagc_global->gaz_lexicon == NULL)
	{
		return FALSE;
	}
#endif
	if (!setup_default_defs(pagc_global))
	{
		return FALSE;
	}
	return install_def_block_table(pagc_global);
}

#endif

/* Release process-level default definitions, rules, and lexicons. */
void
close_stand_process(PAGC_GLOBAL *pagc_global)
{
	if (pagc_global == NULL)
	{
		return;
	}
	DBG("remove_default_defs(__pagc_global__)");
	remove_default_defs(pagc_global);
	DBG("destroy_rules(__pagc_global__->rules) ;");
	destroy_rules(pagc_global->rules);
	DBG("destroy_lexicon(__pagc_global__->addr_lexicon)");
	destroy_lexicon(pagc_global->addr_lexicon);
	DBG("destroy_lexicon(__pagc_global__->poi_lexicon)");
	destroy_lexicon(pagc_global->poi_lexicon);
#ifdef GAZ_LEXICON
	DBG("destroy_lexicon(__pagc_global__->gaz_lexicon)");
	destroy_lexicon(pagc_global->gaz_lexicon);
#endif
}

/* Allocate and initialize per-context standardizer state (errors belongs to the
 * dataset context). Returns NULL on allocation failure. */
STAND_PARAM *
init_stand_context(PAGC_GLOBAL *global, ERR_PARAM *errors, int exhaustive_flag)
{
	STAND_PARAM *stand = pagc_calloc(1, sizeof(*stand), errors);

	if (stand == NULL)
		return NULL;

	stand->stz_info = create_segments(errors);
	if (stand->stz_info)
		stand->standard_fields = pagc_calloc_2d(MAXOUTSYM, MAXFLDLEN, sizeof(char), errors);
	if (stand->standard_fields == NULL)
	{
		close_stand_context(stand);
		return NULL;
	}

	stand->analyze_complete = exhaustive_flag;
	stand->errors = errors;
	stand->rules = global->rules;
	stand->address_lexicon = global->addr_lexicon;
	stand->poi_lexicon = global->poi_lexicon;
#ifdef GAZ_LEXICON
	stand->gaz_lexicon = global->gaz_lexicon;
#endif
	stand->default_def = global->default_def;
	stand->def_block_defs = global->def_block_defs;
	return stand;
}

/* Release per-context STAND_PARAM state and segment buffers. */
void
close_stand_context(STAND_PARAM *stand)
{
	if (stand == NULL)
		return;
	destroy_segments(stand->stz_info);
	pagc_free_2d(stand->standard_fields, MAXOUTSYM);
	free(stand);
}

/* Evaluate the scanned input and populate output fields; returns FALSE on error. */
static int
close_stand_field(STAND_PARAM *stand)
{
	if (evaluator(stand))
	{
		stuff_fields(stand);
		return TRUE;
	}
	pagc_error(stand->errors, "_Close_Stand_Field_: Address failed to standardize");
	return FALSE;
}
