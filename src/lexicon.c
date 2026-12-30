/* lexicon.c

This file reads the lexicon definitions into a chained
hash table and handles the lookups of words in the hash table,
returning definitions in the form of an input symbol and a
standardized text.

Prototype 7H08 (This file was written by Walter Sinclair).

This file is part of pagc.

Copyright (c) 2008 Walter Bruce Sinclair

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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include "pagc_api.h"

/* Hash table size should be prime. */
#define LEXICON_HTABSIZE 7561

#ifdef BUILD_API
#include "pagc_std_api.h"
#endif

/* local prototypes */
static unsigned calc_hash(const char *);
static ENTRY **create_hash_table(ERR_PARAM *);
static int add_dict_entry(ERR_PARAM *, ENTRY **, char *, int, SYMB, char *);

#ifndef BUILD_API
static char *convert_field(char *, char *);
static int read_lexicon(ERR_PARAM *, ENTRY **, FILE *);
#endif

static int append_new_def(ERR_PARAM *, ENTRY *, SYMB, char *, int);
static unsigned elf_hash(const char *);

#ifdef BUILD_API

LEXICON *
lex_init(ERR_PARAM *err_p)
{
	LEXICON *lex = pagc_calloc(1, sizeof(*lex), err_p);

	if (!lex)
		return NULL;

	lex->hash_table = create_hash_table(err_p);
	if (lex->hash_table == NULL)
	{
		lex_free(lex);
		return NULL;
	}

	lex->err_p = err_p;

	return lex;
}

int
lex_add_entry(LEXICON *lex, int seq, char *word, char *stdword, SYMB token)
{
	if (!is_input_symbol(token))
		return FALSE;
	return add_dict_entry(lex->err_p, lex->hash_table, word, seq - 1, token, stdword);
}

void
lex_free(LEXICON *lex)
{
	if (!lex)
		return;
	destroy_lexicon(lex->hash_table);
	free(lex);
}

#else

/* Load lexicon and optional gazetteer files into a hash table; returns NULL on error. */
ENTRY **
create_lexicon(PAGC_GLOBAL *glo_p, const char *lex_name, const char *gaz_name)
{
	FILE *gaz_file, *dict_file;
	ENTRY **hash_table;

	if ((hash_table = create_hash_table(glo_p->process_errors)) == NULL)
	{
		return NULL;
	}
	if (gaz_name != NULL)
	{
		if ((gaz_file = open_aux_file(glo_p, gaz_name)) == NULL)
			return NULL;
		if (!read_lexicon(glo_p->process_errors, hash_table, gaz_file))
		{
			fclose(gaz_file);
			return NULL;
		}
		fclose(gaz_file);
	}

	if ((dict_file = open_aux_file(glo_p, lex_name)) == NULL)
		return NULL;
	if (!read_lexicon(glo_p->process_errors, hash_table, dict_file))
	{
		fclose(dict_file);
		return NULL;
	}
	fclose(dict_file);
	return hash_table;
}

/* Read CSV entries from CFile into hash_table; returns FALSE on error. */
static int
read_lexicon(ERR_PARAM *err_p, ENTRY **hash_table, FILE *CFile)
{
	char record_buffer[MAXSTRLEN];
	char lookup_str[MAXTEXT];
	char num_str[MAXTEXT];
	int cur_token;
	int num_def;
	char standard_str[MAXTEXT];
	char *next_str;

	while (!feof(CFile))
	{
		BLANK_STRING(record_buffer);
		fgets(record_buffer, MAXSTRLEN, CFile);

#ifdef SEW_NOT_SURE_IF_WE_NEED_THIS
		/* Skip blank lines. */
		if (strspn(record_buffer, " \t\r\n") == strlen(record_buffer))
			continue;
#endif

		if ((next_str = convert_field(num_str, record_buffer)) == NULL)
		{
			break;
		}
		sscanf(num_str, "%d", &num_def);
		next_str = convert_field(lookup_str, next_str);
		next_str = convert_field(num_str, next_str);
		sscanf(num_str, "%d", &cur_token);
		next_str = convert_field(standard_str, next_str);
		if (add_dict_entry(err_p, hash_table, lookup_str, (num_def - 1), cur_token, standard_str) == ERR_FAIL)
		{
			return FALSE;
		}
	}
	return TRUE;
}

/* Extract the next CSV field from inp into buf, returning the rest or NULL. */
static char *
convert_field(char *buf, char *inp)
{
	char c;
	char *d = buf;
	char *s = inp;

	BLANK_STRING(d);
	/* Leading whitespace terminates reading. */
	if (isspace((unsigned char)*s))
		return NULL;
	while ((c = *s++) != SENTINEL)
	{
		if (c == '\"' || c == '\r')
			continue; /* Ignore quotes and carriage returns. */
		if (c == '\n' || c == ',')
		{
			BLANK_STRING(d);
			return s;
		}
		*d++ = c;
	}
	return NULL;
}

#endif

void
destroy_lexicon(ENTRY **hash_table)
{
	unsigned i;

	if (!hash_table)
		return;
	for (i = 0; i < LEXICON_HTABSIZE; i++)
	{
		ENTRY *entry = hash_table[i];

		while (entry)
		{
			ENTRY *next = entry->Next;

			destroy_def_list(entry->DefList);
			free(entry->Lookup);
			free(entry);
			entry = next;
		}
	}
	DBG("destroy_lexicon: i=%d", i);
	free(hash_table);
	DBG("leaving destroy_lexicon");
}

void
destroy_def_list(DEF *def)
{
	while (def)
	{
		DEF *next = def->Next;

		if (!def->Protect)
			free(def->Standard);
		free(def);
		def = next;
	}
}

/* Look up lookup_str in hash_table, returning the entry or NULL. */
ENTRY *
find_entry(ENTRY **hash_table, const char *lookup_str)
{
	ENTRY *entry;
	unsigned hash_index;

	hash_index = calc_hash(lookup_str);
	for (entry = hash_table[hash_index]; entry != NULL; entry = entry->Next)
	{
		if (strcmp(lookup_str, entry->Lookup) == 0)
		{
			return entry;
		}
	}
	return entry;
}

#define US sizeof(unsigned)
static unsigned
elf_hash(const char *key_str)
{
	unsigned h;
	unsigned g;
	unsigned c;

	h = 0;
	while ((c = (unsigned)*key_str) != '\0')
	{
		h = (h << US) + c;
		g = h & (~(~0U >> US));
		if (g)
			h ^= g >> (US * 6);
		h &= ~g;
		key_str++;
	}
	return h;
}

static unsigned
calc_hash(const char *key_str)
{
	unsigned h;

	h = elf_hash(key_str);
	return (h % LEXICON_HTABSIZE);
}

static ENTRY **
create_hash_table(ERR_PARAM *err_p)
{ return pagc_calloc(LEXICON_HTABSIZE, sizeof(ENTRY *), err_p); }

static int
add_dict_entry(ERR_PARAM *err_p, ENTRY **hash_table, char *lookup_str, int def_num, SYMB token, char *standard_str)
{
	ENTRY *entry = find_entry(hash_table, lookup_str);
	unsigned hash_index;

	if (entry)
	{
		if (!entry->DefList)
		{
			pagc_error(err_p, "add_dict_entry: Lexical entry lacks definition");
			return ERR_FAIL;
		}
		return append_new_def(err_p, entry, token, standard_str, def_num);
	}

	entry = pagc_alloc(sizeof(*entry), err_p);
	if (!entry)
		return ERR_FAIL;
	entry->Lookup = pagc_strdup(lookup_str, err_p);
	if (!entry->Lookup)
	{
		free(entry);
		return ERR_FAIL;
	}

	hash_index = calc_hash(lookup_str);
	entry->DefList = create_def(token, standard_str, def_num, FALSE, err_p);
	if (!entry->DefList)
	{
		free(entry->Lookup);
		free(entry);
		return ERR_FAIL;
	}
	entry->Next = hash_table[hash_index];
	hash_table[hash_index] = entry;
	return TRUE;
}

/* Append a definition to E; returns FALSE if type t already exists or ERR_FAIL on OOM. */
static int
append_new_def(ERR_PARAM *err_p, ENTRY *E, SYMB t, char *text, int def_num)
{

	DEF *D;
	DEF *pd;
	DEF *cd;
	for (cd = E->DefList, pd = NULL; cd != NULL; cd = cd->Next)
	{
		pd = cd;
		/* Avoid duplicate definitions for the same input symbol type. */
		if (cd->Type == t)
		{
			return FALSE;
		}
	}
	D = create_def(t, text, def_num, FALSE, err_p);
	if (D == NULL)
	{
		return ERR_FAIL;
	}
	if (pd == NULL)
	{
		E->DefList = D;
	}
	else
	{
		D->Next = pd->Next;
		pd->Next = D;
	}
	return TRUE;
}

DEF *
create_def(SYMB token, char *standard_str, int order, int is_default, ERR_PARAM *err_p)
{
	DEF *def = pagc_alloc(sizeof(*def), err_p);

	if (!def)
		return NULL;
	def->Type = token;
	def->Order = order;
	def->Protect = is_default;
	def->Next = NULL;
	def->Standard = is_default ? NULL : pagc_strdup(standard_str, err_p);
	if (!is_default && !def->Standard)
	{
		free(def);
		return NULL;
	}
	return def;
}

/* Print the lexicon for debugging. */
pg_attribute_unused() static void print_lexicon(ENTRY **hash_table)
{
	unsigned i;
	ENTRY *E;

	if (!hash_table)
		return;

	for (i = 0; i < LEXICON_HTABSIZE; i++)
	{
		E = hash_table[i];
		while (E)
		{
			DEF *D = E->DefList;
			printf("'%s'\n", E->Lookup);
			while (D)
			{
				printf("    %d, %d, %d, '%s'\n", D->Order, D->Type, D->Protect, D->Standard);
				D = D->Next;
			}
			E = E->Next;
		}
	}
}
