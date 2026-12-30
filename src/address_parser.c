#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "postgres.h"
#include "fmgr.h"
#include "funcapi.h"
#include "catalog/pg_type.h"
#include "mb/pg_wchar.h"
#include "utils/builtins.h"

#include "parseaddress-api.h"
#include <string.h>

#undef DEBUG

#ifdef DEBUG
#define DBG(format, arg...) elog(NOTICE, format, ##arg)
#else
#define DBG(format, arg...) ((void)0)
#endif

Datum parse_address(PG_FUNCTION_ARGS);
Datum strip_explicit_country(PG_FUNCTION_ARGS);

PG_FUNCTION_INFO_V1(parse_address);
PG_FUNCTION_INFO_V1(strip_explicit_country);

Datum
parse_address(PG_FUNCTION_ARGS)
{
	TupleDesc tupdesc;
	AttInMetadata *attinmeta;
	ADDRESS *paddr;
	char *str;
	char **values;
	HeapTuple tuple;

	DBG("Start standardize_address");

	str = text_to_cstring(PG_GETARG_TEXT_P(0));

	DBG("str='%s'", str);

	if (get_call_result_type(fcinfo, NULL, &tupdesc) != TYPEFUNC_COMPOSITE)
		ereport(ERROR,
			(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
			 errmsg("function returning record called in context that cannot accept type record")));
	BlessTupleDesc(tupdesc);
	attinmeta = TupleDescGetAttInMetadata(tupdesc);

	paddr = parse_address_cstring(str);

	DBG("setup values array for natts=%d", tupdesc->natts);
	values = (char **)palloc(9 * sizeof(char *));
	values[0] = paddr->num;
	values[1] = paddr->street;
	values[2] = paddr->street2;
	values[3] = paddr->address1;
	values[4] = paddr->city;
	values[5] = paddr->st;
	values[6] = paddr->zip;
	values[7] = paddr->zipplus;
	values[8] = paddr->cc;

	DBG("calling heap_form_tuple");
	tuple = BuildTupleFromCStrings(attinmeta, values);

	DBG("returning parsed address result");
	PG_RETURN_DATUM(HeapTupleGetDatum(tuple));
}

Datum
strip_explicit_country(PG_FUNCTION_ARGS)
{
	char *input;
	char *working;
	char country_code[3] = {0};
	int db_enc = GetDatabaseEncoding();
	bool convert = address_encoding_needs_utf8(db_enc);

	input = text_to_cstring(PG_GETARG_TEXT_P(0));
	working = convert
		      ? (char *)pg_do_encoding_conversion((unsigned char *)input, (int)strlen(input), db_enc, PG_UTF8)
		      : input;
	if (working == input)
		working = pstrdup(input);

	if (strip_explicit_country_token(working, country_code))
	{
		char *out = convert ? (char *)pg_do_encoding_conversion(
					  (unsigned char *)working, (int)strlen(working), PG_UTF8, db_enc)
				    : working;

		PG_RETURN_TEXT_P(cstring_to_text(out));
	}

	PG_RETURN_TEXT_P(cstring_to_text(input));
}
