/*
 * parseaddress-api.c - utility to crack a string into address, city st zip
 *
 * Copyright 2006 Stephen Woodbridge
 * Copyright 2026 Darafei Praliaskouski <me@komzpa.net>
 *
 * This code is released under and MIT-X style license,
 *
 * Stphen Woodbridge
 * woodbri@swoodbridge.com
 * woodbr@imaptools.com
 *
 */

#include <limits.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>

#if PCRE_VERSION <= 1
#include <pcre.h>
#define PARSE_CASELESS PCRE_CASELESS
#define PARSE_UCP (PCRE_UTF8 | PCRE_UCP)
#else
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#define PARSE_CASELESS PCRE2_CASELESS
#ifdef PCRE2_MATCH_INVALID_UTF
#define PARSE_UCP ((int)(PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF))
#else
#define PARSE_UCP ((int)(PCRE2_UTF | PCRE2_UCP))
#endif
#endif

#include "parseaddress-api.h"
#ifndef PAGC_STANDALONE
#include "mb/pg_wchar.h"
#include "miscadmin.h"
#endif
#include "utils/memutils.h"

#undef DEBUG

#ifdef DEBUG
#define DBG(format, arg...) elog(NOTICE, format, ##arg)
#else
#define DBG(format, arg...) ((void)0)
#endif

const char *parseaddress_cvsid(void);
static int is_parse_separator(unsigned char c);
static size_t normalize_address_input(char *s);
static size_t normalize_country_token(const char *src, char *dst, size_t dst_size);
static bool ends_with_postal_macro(const char *s);
static bool ends_with_supported_macro(const char *s);
static bool is_us_ca_state_token(const char *token);
static bool extract_trailing_country(char *s, char *country_code);

static const char *const us_zip_regex = "\\b(\\d{5})[-\\s]{0,1}?(\\d{0,4})?$";
static const char *const canada_zip_regex = "\\b([a-z]\\d[a-z]\\s?\\d[a-z]\\d)$";
static const char *const canada_province_regex = "^(?-xism:(?i:(?=[abmnopqsy])(?:n[blstu]|[am]b|[bq]c|on|pe|sk|yt)))$";
#define US_CA_STATE_PATTERN \
	"(?-xism:(?i:(?=[abcdfghiklmnopqrstuvwy])(?:a(?:l(?:a(?:bam|sk)a|berta)?|mer(?:ican)?\\ samoa|r(?:k(?:ansas)?|izona)?|[kszb])|s(?:a(?:moa|skatchewan)|outh\\ (?:carolin|dakot)a|\\ (?:carolin|dakot)a|[cdk])|c(?:a(?:lif(?:ornia)?)?|o(?:nn(?:ecticut)?|lorado)?|t)|d(?:e(?:la(?:ware)?)?|istrict\\ of\\ columbia|c)|f(?:l(?:(?:orid)?a)?|ederal\\ states\\ of\\ micronesia|m)|m(?:i(?:c(?:h(?:igan)?|ronesia)|nn(?:esota)?|ss(?:(?:issipp|our)i)?)?|a(?:r(?:shall(?:\\ is(?:l(?:and)?)?)?|yland)|ss(?:achusetts)?|ine|nitoba)?|o(?:nt(?:ana)?)?|[ehdnstpb])|g(?:u(?:am)?|(?:eorgi)?a)|h(?:awai)?i|i(?:d(?:aho)?|l(?:l(?:inois)?)?|n(?:d(?:iana)?)?|(?:ow)?a)|k(?:(?:ansa)?s|(?:entuck)?y)|l(?:a(?:b(?:ra|or)dor)?|ouisiana)|n(?:e(?:w(?:\\ (?:foundland(?:\\ and\\ lab(?:ra|or)dor)?|hampshire|jersey|mexico|(?:yor|brunswic)k)|foundland(?:\\ and\\ lab(?:ra|or)dor)?)|(?:brask|vad)a)?|o(?:rth(?:\\ (?:mariana(?:\\ is(?:l(?:and)?)?)?|(?:carolin|dakot)a)|west\\ territor(?:ies|y))|va\\ scotia)|\\ (?:carolin|dakot)a|u(?:navut)?|[vhjmycdblsf]|w?t)|o(?:h(?:io)?|k(?:lahoma)?|r(?:egon)?|n(?:t(?:ario)?)?)|p(?:a(?:lau)?|e(?:nn(?:sylvania)?|i)?|r(?:ince\\ edward\\ island)?|w|uerto\\ rico)|r(?:hode\\ island|i)|t(?:e(?:nn(?:essee)?|xas)|[nx])|ut(?:ah)?|v(?:i(?:rgin(?:\\ islands|ia))?|(?:ermon)?t|a)|w(?:a(?:sh(?:ington)?)?|i(?:sc(?:onsin)?)?|y(?:oming)?|(?:est)?\\ virginia|v)|b(?:ritish\\ columbia|c)|q(?:uebe)?c|y(?:ukon|t))))$"
static const char *const us_ca_state_regex = "\\b" US_CA_STATE_PATTERN;
static const char *const us_ca_state_exact_regex = "^" US_CA_STATE_PATTERN;
typedef struct country_alias {
	const char *alias;
	const char *alpha2;
} CountryAlias;

static const CountryAlias country_aliases[] = {
#include "parseaddress-countries.h"
};

static bool
is_ascii_alpha(unsigned char c)
{ return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

static int
is_parse_separator(unsigned char c)
{ return ispunct(c) || isspace(c); }

static size_t
normalize_address_input(char *s)
{
	size_t write_pos = 0;
	bool previous_was_space = false;

	if (!s)
		return 0;

	/*
	 * Canonicalize the input in place before regex parsing:
	 *   * periods behave like separators
	 *   * repeated whitespace collapses to one space
	 *   * trailing whitespace is removed
	 */
	for (size_t read_pos = 0; s[read_pos] != '\0'; read_pos++)
	{
		unsigned char current = (s[read_pos] == '.') ? ' ' : (unsigned char)s[read_pos];

		if (current < 0x80 && isspace(current))
		{
			if (!write_pos || previous_was_space)
				continue;

			previous_was_space = true;
		}
		else
		{
			previous_was_space = false;
		}

		s[write_pos] = (char)current;
		write_pos++;
	}

	if (write_pos && (unsigned char)s[write_pos - 1] < 0x80 && isspace((unsigned char)s[write_pos - 1]))
		write_pos--;

	s[write_pos] = '\0';
	return write_pos;
}

static size_t
normalize_country_token(const char *src, char *dst, size_t dst_size)
{
	size_t write_pos = 0;
	bool previous_was_space = false;

	if (!src || !dst || !dst_size)
		return 0;

	while (*src != '\0' && write_pos + 1 < dst_size)
	{
		unsigned char current = (unsigned char)*src;
		size_t sep_len = 0;

		if (current < 0x80)
		{
			if (isspace(current) || ispunct(current))
				sep_len = 1;
		}
		else
		{
			int ovect[OVECCOUNT];

			if (match("^[\\s\\p{P}\\x{200B}]+", src, ovect, PARSE_UCP) > 0 && ovect[1] > 0)
				sep_len = (size_t)ovect[1];
		}

		if (sep_len > 0)
		{
			src += sep_len;
			if (!write_pos || previous_was_space)
				continue;

			dst[write_pos++] = ' ';
			previous_was_space = true;
			continue;
		}
		if (is_ascii_alpha(current))
		{
			if (current >= 'a' && current <= 'z')
				current = (unsigned char)(current - ('a' - 'A'));
			dst[write_pos++] = (char)current;
			previous_was_space = false;
			src++;
			continue;
		}
		src++;
	}

	if (write_pos && dst[write_pos - 1] == ' ')
		write_pos--;

	dst[write_pos] = '\0';
	return write_pos;
}

static int
compare_country_alias(const void *lhs, const void *rhs)
{
	const CountryAlias *left = (const CountryAlias *)lhs;
	const CountryAlias *right = (const CountryAlias *)rhs;

	return strcmp(left->alias, right->alias);
}

const char *
country_code_from_name(const char *country_name)
{
	CountryAlias key;
	char normalized_country[128];
	const CountryAlias *match;

	if (!normalize_country_token(country_name, normalized_country, sizeof(normalized_country)))
		return NULL;

	key.alias = normalized_country;
	key.alpha2 = NULL;
	match = bsearch(
	    &key, country_aliases, lengthof(country_aliases), sizeof(country_aliases[0]), compare_country_alias);

	return match ? match->alpha2 : NULL;
}

/*
 * Recognize the right-most macro shape that this parser already knows how to
 * consume. That lets us conservatively strip trailing countries without
 * erasing ordinary trailing qualifiers, and still supports short ZIP fragments
 * once they are paired with a valid trailing state/province.
 */
static int
match_us_ca_state_tail(const char *s, int *ovect)
{ return match(us_ca_state_regex, s, ovect, PARSE_CASELESS | PARSE_UCP); }

static bool
ends_with_canada_province_code(const char *s)
{
	int ovect[OVECCOUNT];

	if (!s || *s == '\0')
		return false;

	return match("\\b(?:AB|BC|MB|NB|NL|NS|NT|NU|ON|PE|QC|SK|YT)$", s, ovect, PARSE_CASELESS | PARSE_UCP) > 0;
}

static bool
ends_with_postal_macro(const char *s)
{
	int macro_ovect[OVECCOUNT];
	int rc;
	char *state_probe;

	if (!s || *s == '\0')
		return false;

	rc = match(us_zip_regex, s, macro_ovect, 0);
	if (rc >= 2)
		return true;

	rc = match(canada_zip_regex, s, macro_ovect, PARSE_CASELESS);
	if (rc >= 1)
		return true;

	rc = match("\\b(\\d{2,4})$", s, macro_ovect, 0);
	if (rc < 2)
		return false;

	state_probe = pstrdup(s);
	*(state_probe + macro_ovect[0]) = '\0';
	(void)clean_trailing_punct(state_probe);

	rc = match_us_ca_state_tail(state_probe, macro_ovect);
	pfree(state_probe);

	return rc > 0;
}

static bool
ends_with_supported_macro(const char *s)
{
	int macro_ovect[OVECCOUNT];

	if (ends_with_postal_macro(s))
		return true;

	return match_us_ca_state_tail(s, macro_ovect) > 0;
}

static bool
is_us_ca_state_token(const char *token)
{
	int state_ovect[OVECCOUNT];

	if (!token || *token == '\0')
		return false;

	return match(us_ca_state_exact_regex, token, state_ovect, PARSE_CASELESS) > 0;
}

/*
 * Strip a trailing country token with a bounded suffix scan so long inputs
 * never trigger regex backtracking. State/province abbreviations that collide
 * with ISO country codes (for example PA, CA) require a preceding postal code.
 */
static bool
extract_trailing_country(char *s, char *country_code)
{
	size_t len;
	size_t scan_limit;
	size_t pos;
	int ovect[OVECCOUNT];
	int full_state_start = -1;

	if (!s || !country_code)
		return false;

	len = strlen(s);
	if (len < 2 || !is_ascii_alpha((unsigned char)s[len - 1]))
		return false;

	if (match_us_ca_state_tail(s, ovect) > 0)
		full_state_start = ovect[0];

	scan_limit = len > 68 ? len - 68 : 0;
	if (match("(?<![A-Za-z,'\\s\\x{200B}-])[A-Za-z,'\\s\\x{200B}-]+\\z", s + scan_limit, ovect, PARSE_UCP) <= 0 ||
	    ovect[0] < 0)
		return false;

	/* Try longest suffix first (e.g. "United States of America" before "America"). */
	pos = scan_limit + (size_t)ovect[0];
	while (match("[\\s,\\x{200B}]+", s + pos, ovect, PARSE_UCP) > 0 && ovect[0] >= 0 && ovect[1] > ovect[0])
	{
		size_t sep_pos = pos + (size_t)ovect[0];
		size_t cand_start = pos + (size_t)ovect[1];
		const char *candidate;
		const char *matched_country_code;
		char saved;
		bool valid;

		pos = cand_start;
		if (sep_pos == 0 || len - cand_start < 2)
			continue;
		/* Never split inside a trailing recognized state/territory name (e.g. "North Mariana Is"). */
		if (full_state_start >= 0 && full_state_start < (int)sep_pos)
			continue;

		candidate = s + cand_start;
		matched_country_code = country_code_from_name(candidate);
		if (!matched_country_code)
			continue;

		saved = s[sep_pos];
		s[sep_pos] = '\0';
		valid = (len - cand_start == 2 && is_us_ca_state_token(candidate))
			    ? (ends_with_postal_macro(s) ||
			       (strcmp(matched_country_code, "CA") == 0 && ends_with_canada_province_code(s)))
			    : ends_with_supported_macro(s);
		if (!valid)
		{
			s[sep_pos] = saved;
			continue;
		}

		strcpy(country_code, matched_country_code);
		(void)clean_trailing_punct(s);
		return true;
	}

	return false;
}

bool
strip_explicit_country_token(char *s, char *country_code)
{
	size_t normalized_length;

	if (!s || !country_code)
		return false;

	normalized_length = normalize_address_input(s);
	if (!normalized_length)
		return false;

	(void)clean_trailing_punct(s);
	return extract_trailing_country(s, country_code);
}

static const char *
get_state_regex(const char *st)
{
#include "parseaddress-stcities.h"

	if (!st || strlen(st) != 2)
		return NULL;

	for (int i = 0; i < NUM_STATES; i++)
	{
		int cmp = strcmp(states[i], st);

		if (!cmp)
			return stcities[i];
		if (cmp > 0)
			return NULL;
	}
	return NULL;
}

/*
 * Trim trailing punctuation and whitespace.
 * Returns 1 if a trailing comma was removed, 0 otherwise.
 */
int
clean_trailing_punct(char *s)
{
	size_t len;
	unsigned char last;
	int ovect[OVECCOUNT];
	int ret = 0;

	if (!s || *s == '\0')
		return 0;

	len = strlen(s);
	last = (unsigned char)s[len - 1];
	if (is_ascii_alpha(last) || (last >= '0' && last <= '9'))
		return 0;

	if (match("(?<![\\s\\p{P}\\x{00AD}\\x{200B}$+<=>^`|~])[\\s\\p{P}\\x{00AD}\\x{200B}$+<=>^`|~]+\\z",
		  s,
		  ovect,
		  PARSE_UCP) > 0 &&
	    ovect[0] >= 0)
	{
		if (memchr(s + ovect[0], ',', len - (size_t)ovect[0]) != NULL)
			ret = 1;
		s[ovect[0]] = '\0';
	}
	return ret;
}

static char *
clean_leading_punct(char *s)
{
	if (!s)
		return NULL;

	while (*s != '\0' && is_parse_separator((unsigned char)*s))
		s++;

	return s;
}

void
strtoupper(char *s)
{
	if (!s)
		return;

	while (*s != '\0')
	{
		*s = toupper((unsigned char)*s);
		s++;
	}
}

#if PCRE_VERSION <= 1
int
match(const char *pattern, const char *s, int *ovect, int options)
{
	const char *error;
	int erroffset;
	pcre *re;
	int rc;

	re = pcre_compile(pattern, options, &error, &erroffset, NULL);
	if (!re)
		return -99;

	rc = pcre_exec(re, NULL, s, strlen(s), 0, 0, ovect, OVECCOUNT);
	pcre_free(re);

	if (rc < 0)
		return rc;
	if (!rc)
		rc = OVECPAIRS; /* more matches than ovector can hold */

	return rc;
}
#else
int
match(const char *pattern, const char *s, int *ovect, int options)
{
	int errorcode;
	PCRE2_SIZE erroffset;
	pcre2_code *re;
	pcre2_match_context *mctx;
	int rc;
	pcre2_match_data *match_data;
	const PCRE2_SIZE *ovect2;
	size_t length = strlen(s);

	if (length > INT_MAX)
		return -99;

#ifndef PAGC_STANDALONE
	CHECK_FOR_INTERRUPTS();
#endif

	re =
	    pcre2_compile((PCRE2_SPTR8)pattern, PCRE2_ZERO_TERMINATED, (uint32_t)options, &errorcode, &erroffset, NULL);
	if (!re)
		return -99;

	match_data = pcre2_match_data_create(OVECPAIRS, NULL);
	if (!match_data)
	{
		pcre2_code_free(re);
		return -99;
	}

	mctx = pcre2_match_context_create(NULL);
	if (!mctx)
	{
		pcre2_match_data_free(match_data);
		pcre2_code_free(re);
		return -99;
	}
	pcre2_set_match_limit(mctx, 100000);
	pcre2_set_depth_limit(mctx, 10000);

	rc = pcre2_match(re, (PCRE2_SPTR8)s, length, 0, 0, match_data, mctx);
#ifndef PCRE2_MATCH_INVALID_UTF
	if (rc < PCRE2_ERROR_NOMATCH && (options & PARSE_UCP))
	{
		pcre2_match_context_free(mctx);
		pcre2_code_free(re);
		pcre2_match_data_free(match_data);
		return match(pattern, s, ovect, options & ~PARSE_UCP);
	}
#endif

	if (rc < 0)
	{ /* no match or error */
		pcre2_match_context_free(mctx);
		pcre2_code_free(re);
		pcre2_match_data_free(match_data);
		return rc;
	}

	if (!rc)
	{ /* more matches than ovector can hold */
		rc = OVECPAIRS;
	}

	/* Offsets fit in the subject length. Keep -1 for unmatched groups. */
	ovect2 = pcre2_get_ovector_pointer(match_data);
	for (int i = 0; i < rc; i++)
	{
		size_t start = 2 * (size_t)i;
		size_t end = start + 1;

		ovect[start] = ovect2[start] == PCRE2_UNSET ? -1 : (int)ovect2[start];
		ovect[end] = ovect2[end] == PCRE2_UNSET ? -1 : (int)ovect2[end];
	}

	pcre2_match_context_free(mctx);
	pcre2_code_free(re);
	pcre2_match_data_free(match_data);
	return rc;
}
#endif

ADDRESS *
parseaddress(HHash *stH, char *s, int *reterr)
{

#include "parseaddress-regex.h"

	int ovect[OVECCOUNT];
	char *state = NULL;
	const char *regx;
	size_t normalized_length;
	bool explicit_country = false;
	int rc;
	ADDRESS *ret;
#ifdef USE_HSEARCH
	ENTRY e, *ep;
	int err;
#else
	char *key;
	const char *val;
#endif

	ret = (ADDRESS *)palloc0(sizeof(ADDRESS));

	if (!s || *s == '\0')
		return ret;

	/* check if we were passed a lat lon */
	rc = match("^\\s*([-+]?\\d+(\\.\\d*)?)[\\,\\s]+([-+]?\\d+(\\.\\d*)?)\\s*$", s, ovect, 0);
	if (rc >= 4 && ovect[2] >= 0 && ovect[3] >= 0 && ovect[6] >= 0)
	{
		char saved = s[ovect[3]];
		double lat;
		double lon;

		s[ovect[3]] = '\0';
		lat = strtod(s + ovect[2], NULL);
		lon = strtod(s + ovect[6], NULL);
		if (lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0)
		{
			ret->lat = lat;
			ret->lon = lon;
			return ret;
		}
		s[ovect[3]] = saved;
	}

	/* Normalize spacing before the heavier regex-based parsing begins. */
	normalized_length = normalize_address_input(s);
	if (!normalized_length)
		return ret;

	/* clean trailing punctuation */
	(void)clean_trailing_punct(s);

	if (*s == '\0')
		return ret;

	/* assume country code is US */

	ret->cc = (char *)palloc0(3 * sizeof(char));
	strcpy(ret->cc, "US");

	explicit_country = extract_trailing_country(s, ret->cc);

	/* get US zipcode components */

	rc = match(us_zip_regex, s, ovect, 0);
	if (rc >= 2)
	{
		ret->zip = (char *)palloc0((ovect[3] - ovect[2] + 1) * sizeof(char));
		strncpy(ret->zip, s + ovect[2], ovect[3] - ovect[2]);
		if (rc >= 3 && ovect[5] > ovect[4])
		{
			ret->zipplus = (char *)palloc0((ovect[5] - ovect[4] + 1) * sizeof(char));
			strncpy(ret->zipplus, s + ovect[4], ovect[5] - ovect[4]);
		}
		/* truncate the postalcode off the string */
		*(s + ovect[0]) = '\0';
	}
	/* get canada zipcode components */
	else
	{
		rc = match(canada_zip_regex, s, ovect, PARSE_CASELESS);
		if (rc >= 1)
		{
			ret->zip = (char *)palloc0((ovect[1] - ovect[0] + 1) * sizeof(char));
			strncpy(ret->zip, s + ovect[0], ovect[1] - ovect[0]);
			if (!explicit_country)
				strcpy(ret->cc, "CA");
			/* truncate the postalcode off the string */
			*(s + ovect[0]) = '\0';
		}
		else
		{
			int state_ovect[OVECCOUNT];
			char *state_probe;

			/*
			 * Accept a short trailing ZIP fragment only when removing it exposes
			 * a valid trailing state/province. That keeps "MA 021" working
			 * without turning arbitrary suffixes like "Suite 201" into ZIPs.
			 */
			rc = match("\\b(\\d{2,4})$", s, ovect, 0);
			if (rc >= 2)
			{
				state_probe = pstrdup(s);
				*(state_probe + ovect[0]) = '\0';
				(void)clean_trailing_punct(state_probe);

				rc = match_us_ca_state_tail(state_probe, state_ovect);
				pfree(state_probe);

				if (rc > 0)
				{
					ret->zip = (char *)palloc0((ovect[3] - ovect[2] + 1) * sizeof(char));
					strncpy(ret->zip, s + ovect[2], ovect[3] - ovect[2]);
					*(s + ovect[0]) = '\0';
				}
			}
		}
	}

	/* clean trailing punctuation */
	(void)clean_trailing_punct(s);
	if (!explicit_country)
		explicit_country = extract_trailing_country(s, ret->cc);
	ret->explicit_country = explicit_country;
	(void)clean_trailing_punct(s);

	/* get state components */

	rc = match_us_ca_state_tail(s, ovect);
	if (rc > 0)
	{
		state = (char *)palloc0((ovect[1] - ovect[0] + 1) * sizeof(char));
		strncpy(state, s + ovect[0], ovect[1] - ovect[0]);

		/* truncate the state/province off the string */
		*(s + ovect[0]) = '\0';

		/* lookup state in hash and get abbreviation */
		strtoupper(state);
#ifdef USE_HSEARCH
		e.key = state;
		err = hsearch_r(e, FIND, &ep, stH);
		if (err)
		{
			ret->st = (char *)palloc0(3 * sizeof(char));
			strcpy(ret->st, ep->data);
		}
#else
		key = state;
		val = (char *)hash_get(stH, key);
		if (val)
		{
			ret->st = pstrdup(val);
		}
#endif
		else
		{
			*reterr = 1002;
			return NULL;
		}

		/* Check for a Canadian province. */
		rc = match(canada_province_regex, ret->st, ovect, PARSE_CASELESS);
		if (rc > 0 && !explicit_country)
		{
			strcpy(ret->cc, "CA");
		}
	}

	/* clean trailing punctuation */
	(void)clean_trailing_punct(s);

	/* get city components */

	/*
	 * This part is ambiguous without punctuation after the street
	 * because we can have any of the following forms:
	 *
	 * num predir? prefixtype? street+ suffixtype? suffdir?,
	 *     ((north|south|east|west)? city)? state? zip?
	 *
	 * and technically num can be of the form:
	 *
	 *   pn1? n1 pn2? n2? sn2?
	 * where
	 * pn1 is a prefix character
	 * n1  is a number
	 * pn2 is a prefix character
	 * n2  is a number
	 * sn2 is a suffix character
	 *
	 * and a trailing letter might be [NSEW] which predir can also be
	 *
	 * So it is ambiguous whether a directional between street and city
	 * belongs to which component. Further since the street and the city
	 * are both just a string of arbitrary words, it is difficult if not
	 * impossible to determine if a given word belongs to one side or the
	 * other.
	 *
	 * So for the best results users should include a comma after the street.
	 *
	 * The approach will be as follows:
	 *   1. look for a comma and assume this is the separator
	 *   2. if we can find a state specific regex try that
	 *   3. else loop through an array of possible regex patterns
	 *   4. fail and assume there is no city
	 */

	/* look for a comma */
	DBG("parse_address: s=%s", s);

	regx = "(?:,\\s*)([^,]+)$";
	rc = match(regx, s, ovect, 0);
	DBG("Checked for comma: %d", rc);
	if (rc <= 0 && ret->st && strlen(ret->st))
	{
		/* look for state specific regex */
		regx = get_state_regex(ret->st);
		if (regx)
			rc = match(regx, s, ovect, 0);
	}
	DBG("Checked for state-city: %d", rc);
	if (rc <= 0)
	{
		/* Try the remaining city regex patterns. */
		for (int i = 0; i < nreg; i++)
		{
			rc = match(t_regx[i], s, ovect, 0);
			DBG("    rc=%d, i=%d", rc, i);
			if (rc > 0)
				break;
		}
	}
	if (rc > 0)
		DBG("Checked regexs: %d, %d, %d", rc, ovect[2], ovect[3]);
	else
		DBG("Checked regexs: %d", rc);
	if (rc >= 2 && ovect[3] > ovect[2])
	{
		/* we have a match so process it */
		ret->city = (char *)palloc0((ovect[3] - ovect[2] + 1) * sizeof(char));
		strncpy(ret->city, s + ovect[2], ovect[3] - ovect[2]);
		/* Truncate the matched city off the string. */
		*(s + ovect[2]) = '\0';
	}

	/* clean trailing punctuation */
	clean_trailing_punct(s);

	/* Use '@' to mark an intersection; '&' is ambiguous in street names and landmarks. */
	rc = match("^([^@]+)\\s*[@]\\s*([^@]+)$", s, ovect, 0);
	if (rc >= 3)
	{
		s[ovect[3]] = '\0';
		clean_trailing_punct(s + ovect[2]);
		ret->street = pstrdup(s + ovect[2]);

		s[ovect[5]] = '\0';
		ret->street2 = pstrdup(clean_leading_punct(s + ovect[4]));
	}
	else
	{

		/* and the remainder must be the address components */
		ret->address1 = pstrdup(clean_leading_punct(s));

		/* split the number off the street if it exists */
		rc = match("^((?i)[nsew]?\\d+[-nsew]*\\d*[nsew]?\\b)", s, ovect, 0);
		if (rc > 0)
		{
			ret->num = (char *)palloc0((ovect[1] - ovect[0] + 1) * sizeof(char));
			strncpy(ret->num, s, ovect[1] - ovect[0]);
			ret->street = pstrdup(clean_leading_punct(s + ovect[1]));
		}
	}

	return ret;
}

int
load_state_hash(HHash *stH)
{
	char *words[][2] = {{"ALABAMA", "AL"},
			    {"ALASKA", "AK"},
			    {"AMERICAN SAMOA", "AS"},
			    {"AMER SAMOA", "AS"},
			    {"SAMOA", "AS"},
			    {"ARIZONA", "AZ"},
			    {"ARKANSAS", "AR"},
			    {"ARK", "AR"},
			    {"CALIFORNIA", "CA"},
			    {"CALIF", "CA"},
			    {"COLORADO", "CO"},
			    {"CONNECTICUT", "CT"},
			    {"CONN", "CT"},
			    {"DELAWARE", "DE"},
			    {"DELA", "DE"},
			    {"DISTRICT OF COLUMBIA", "DC"},
			    {"FEDERAL STATES OF MICRONESIA", "FM"},
			    {"MICRONESIA", "FM"},
			    {"FLORIDA", "FL"},
			    {"FLA", "FL"},
			    {"GEORGIA", "GA"},
			    {"GUAM", "GU"},
			    {"HAWAII", "HI"},
			    {"IDAHO", "ID"},
			    {"ILLINOIS", "IL"},
			    {"ILL", "IL"},
			    {"INDIANA", "IN"},
			    {"IND", "IN"},
			    {"IOWA", "IA"},
			    {"KANSAS", "KS"},
			    {"KENTUCKY", "KY"},
			    {"LOUISIANA", "LA"},
			    {"MAINE", "ME"},
			    {"MARSHALL ISLAND", "MH"},
			    {"MARSHALL ISL", "MH"},
			    {"MARSHALL IS", "MH"},
			    {"MARSHALL", "MH"},
			    {"MARYLAND", "MD"},
			    {"MASSACHUSETTS", "MA"},
			    {"MASS", "MA"},
			    {"MICHIGAN", "MI"},
			    {"MICH", "MI"},
			    {"MINNESOTA", "MN"},
			    {"MINN", "MN"},
			    {"MISSISSIPPI", "MS"},
			    {"MISS", "MS"},
			    {"MISSOURI", "MO"},
			    {"MONTANA", "MT"},
			    {"MONT", "MT"},
			    {"NEBRASKA", "NE"},
			    {"NEVADA", "NV"},
			    {"NEW HAMPSHIRE", "NH"},
			    {"NEW JERSEY", "NJ"},
			    {"NEW MEXICO", "NM"},
			    {"NEW YORK", "NY"},
			    {"NORTH CAROLINA", "NC"},
			    {"N CAROLINA", "NC"},
			    {"NORTH DAKOTA", "ND"},
			    {"N DAKOTA", "ND"},
			    {"NORTH MARIANA ISL", "MP"},
			    {"NORTH MARIANA IS", "MP"},
			    {"NORTH MARIANA", "MP"},
			    {"NORTH MARIANA ISLAND", "MP"},
			    {"OHIO", "OH"},
			    {"OKLAHOMA", "OK"},
			    {"OREGON", "OR"},
			    {"PALAU", "PW"},
			    {"PENNSYLVANIA", "PA"},
			    {"PENN", "PA"},
			    {"PUERTO RICO", "PR"},
			    {"RHODE ISLAND", "RI"},
			    {"SOUTH CAROLINA", "SC"},
			    {"S CAROLINA", "SC"},
			    {"SOUTH DAKOTA", "SD"},
			    {"S DAKOTA", "SD"},
			    {"TENNESSEE", "TN"},
			    {"TENN", "TN"},
			    {"TEXAS", "TX"},
			    {"UTAH", "UT"},
			    {"VERMONT", "VT"},
			    {"VIRGIN ISLANDS", "VI"},
			    {"VIRGINIA", "VA"},
			    {"WASHINGTON", "WA"},
			    {"WASH", "WA"},
			    {"WEST VIRGINIA", "WV"},
			    {"W VIRGINIA", "WV"},
			    {"WISCONSIN", "WI"},
			    {"WISC", "WI"},
			    {"WYOMING", "WY"},
			    {"ALBERTA", "AB"},
			    {"BRITISH COLUMBIA", "BC"},
			    {"MANITOBA", "MB"},
			    {"NEW BRUNSWICK", "NB"},
			    {"NEW FOUNDLAND AND LABORDOR", "NL"},
			    {"NEW FOUNDLAND AND LABRADOR", "NL"},
			    {"NEWFOUNDLAND AND LABORDOR", "NL"},
			    {"NEWFOUNDLAND AND LABRADOR", "NL"},
			    {"NEW FOUNDLAND", "NL"},
			    {"NEWFOUNDLAND", "NL"},
			    {"LABORDOR", "NL"},
			    {"LABRADOR", "NL"},
			    {"NORTHWEST TERRITORIES", "NT"},
			    {"NORTHWEST TERRITORY", "NT"},
			    {"NWT", "NT"},
			    {"NOVA SCOTIA", "NS"},
			    {"NUNAVUT", "NU"},
			    {"ONTARIO", "ON"},
			    {"ONT", "ON"},
			    {"PRINCE EDWARD ISLAND", "PE"},
			    {"PEI", "PE"},
			    {"QUEBEC", "QC"},
			    {"SASKATCHEWAN", "SK"},
			    {"YUKON", "YT"},
			    {"NF", "NL"},
			    {NULL, NULL}};

#ifdef USE_HSEARCH
	ENTRY e, *ep;
	int err;
#else
	char *key;
	const char *val;
#endif
	int cnt;

	/* count the entries above */
	cnt = 0;
	while (words[cnt][0])
		cnt++;

	DBG("Words cnt=%d", cnt);

#ifdef USE_HSEARCH
	if (!hcreate_r(cnt * 2, stH))
		return 1001;
	for (int i = 0; i < cnt; i++)
	{
		e.key = words[i][0];
		e.data = words[i][1];
		err = hsearch_r(e, ENTER, &ep, stH);
		/* there should be no failures */
		if (!err)
			return 1003;
		e.key = words[i][1];
		e.data = words[i][1];
		err = hsearch_r(e, ENTER, &ep, stH);
		/* there should be no failures */
		if (!err)
			return 1003;
	}
#else
	if (!stH)
		return 1001;
	for (int i = 0; i < cnt; i++)
	{
		key = words[i][0];
		val = words[i][1];
		hash_set(stH, key, (void *)val);
		key = words[i][1];
		hash_set(stH, key, (void *)words[i][1]);
	}
#endif
	return 0;
}

void
free_state_hash(HHash *stH)
{
#ifdef USE_HSEARCH
	if (stH)
		hdestroy_r(stH);
#else
	if (stH)
		hash_free(stH);
#endif
}

typedef struct {
	MemoryContextCallback cb;
	HHash state_hash;
	bool active;
} StateHashCleanup;

static void
state_hash_cleanup_cb(void *arg)
{
	StateHashCleanup *cleanup = (StateHashCleanup *)arg;

	if (cleanup->active)
	{
		free_state_hash(&cleanup->state_hash);
		cleanup->active = false;
	}
}

#ifndef PAGC_STANDALONE
bool
address_encoding_needs_utf8(int encoding)
{
#if PG_VERSION_NUM < 190000
	return encoding != PG_UTF8 && encoding != PG_SQL_ASCII && encoding != PG_MULE_INTERNAL;
#else
	return encoding != PG_UTF8 && encoding != PG_SQL_ASCII;
#endif
}

static char *
convert_field_from_utf8(char *field, int db_enc)
{
	char *converted;

	if (!field || !address_encoding_needs_utf8(db_enc))
		return field;
	converted = (char *)pg_do_encoding_conversion((unsigned char *)field, (int)strlen(field), PG_UTF8, db_enc);
	if (converted != field)
		pfree(field);
	return converted;
}
#endif

ADDRESS *
parse_address_cstring(char *s)
{
	StateHashCleanup *cleanup;
	ADDRESS *parsed;
	char *parse_buf = s;
	int err;
#ifndef PAGC_STANDALONE
	int db_enc = GetDatabaseEncoding();
	bool convert = s && address_encoding_needs_utf8(db_enc);

	if (convert)
		parse_buf = (char *)pg_do_encoding_conversion((unsigned char *)s, (int)strlen(s), db_enc, PG_UTF8);
#endif

	/* Free the state hash via a reset callback rather than PG_TRY so
	 * MinGW builds running under MSVC PostgreSQL do not longjmp through
	 * a module-local catch frame. */
	cleanup = (StateHashCleanup *)palloc0(sizeof(*cleanup));
	cleanup->cb.func = state_hash_cleanup_cb;
	cleanup->cb.arg = cleanup;
	cleanup->active = true;
	MemoryContextRegisterResetCallback(CurrentMemoryContext, &cleanup->cb);

	err = load_state_hash(&cleanup->state_hash);
	if (err)
	{
		if (err == 1001)
			cleanup->active = false;
		else
			state_hash_cleanup_cb(cleanup);
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not load state lookup table (error %d)", err)));
	}

	parsed = parseaddress(&cleanup->state_hash, parse_buf, &err);
	state_hash_cleanup_cb(cleanup);
	if (parse_buf != s)
		pfree(parse_buf);
	if (!parsed)
		ereport(ERROR, (errcode(ERRCODE_INVALID_PARAMETER_VALUE), errmsg("could not parse address")));

#ifndef PAGC_STANDALONE
	if (convert)
	{
		char **fields[] = {&parsed->num,
				   &parsed->street,
				   &parsed->street2,
				   &parsed->address1,
				   &parsed->city,
				   &parsed->st,
				   &parsed->zip,
				   &parsed->zipplus,
				   &parsed->cc};

		for (size_t i = 0; i < lengthof(fields); i++)
			*fields[i] = convert_field_from_utf8(*fields[i], db_enc);
	}
#endif

	return parsed;
}
