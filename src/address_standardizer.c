/*
 * Copyright (c) 2026 Darafei Praliaskouski <me@komzpa.net>
 */

#include "postgres.h"
#include "fmgr.h"
#include "funcapi.h"
#include "catalog/pg_type.h"
#include "utils/memutils.h"
#include "utils/builtins.h"
#include "utils/json.h"

#undef DEBUG

#include "pagc_api.h"
#include "pagc_std_api.h"
#include "std_pg_hash.h"
#include "parseaddress-api.h"

#ifdef PG_MODULE_MAGIC_EXT
PG_MODULE_MAGIC_EXT(.name = "address_standardizer", .version = AS_VERSION);
#else
PG_MODULE_MAGIC;
#endif

Datum debug_standardize_address(PG_FUNCTION_ARGS);
Datum standardize_address(PG_FUNCTION_ARGS);
Datum standardize_address1(PG_FUNCTION_ARGS);

/*
 * The debug serializer walks partially constructed candidates. These helpers
 * keep that path descriptive and non-fatal even when a candidate is sparse.
 */
static const char *
debug_effective_standardized_word(const DEF *definition, const char *input_word)
{
	if (!input_word)
		return NULL;

	if (!definition || definition->Protect || !definition->Standard)
		return input_word;

	return definition->Standard;
}

/* Debug output should label invalid input symbols instead of crashing. */
static const char *
debug_safe_input_symbol_name(SYMB input_symbol)
{
	const char *input_name;

	if (input_symbol < 0 || input_symbol >= MAXINSYM)
		return "INVALID";

	input_name = in_symb_name(input_symbol);
	return input_name ? input_name : "NONE";
}

static const char *
debug_safe_output_symbol_name(SYMB output_symbol)
{
	const char *output_name;

	/*
	 * FAIL terminates a candidate path; it is not part of the printable
	 * output-symbol table. The original analyzer debug output rendered this
	 * sentinel as "NONE".
	 */
	if (output_symbol == FAIL)
		return "NONE";

	if (output_symbol < 0 || output_symbol >= MAXOUTSYM)
		return "INVALID";

	output_name = out_symb_name(output_symbol);
	return output_name ? output_name : "NONE";
}

/* Mirror the analyzer's rule-type labels in the JSON debug output. */
static const char *
debug_rule_type_name(SYMB rule_type)
{
	switch (rule_type)
	{
	case MACRO_C:
		return "MACRO";
	case MICRO_C:
		return "MICRO";
	case ARC_C:
		return "ARC";
	case CIVIC_C:
		return "CIVIC";
	case EXTRA_C:
		return "EXTRA";
	default:
		return "NONE";
	}
}

static void
append_json_string(StringInfo buf, const char *str)
{
	if (!str)
	{
		appendStringInfoString(buf, "null");
		return;
	}
	escape_json(buf, str);
}

/* Emit rule metadata directly from the winning KW recorded on STZ::build_key. */
static void
debug_append_rule_metadata(StringInfo result, const KW *kw)
{
	StringInfoData rule_str;

	if (!kw)
	{
		appendStringInfoString(result,
				       ", \"rule_id\": -1"
				       ", \"rule_string\": null"
				       ", \"rule_type_code\": null"
				       ", \"rule_type\": null"
				       ", \"rule_weight\": null");
		return;
	}

	initStringInfo(&rule_str);
	if (kw->Input && kw->Output)
	{
		for (int i = 0; i < kw->Length && kw->Input[i] != FAIL; i++)
		{
			if (i > 0)
				appendStringInfoChar(&rule_str, ' ');
			appendStringInfo(&rule_str, "%d", kw->Input[i]);
		}
		appendStringInfoString(&rule_str, " -1 ");
		for (int i = 0; i < kw->Length && kw->Output[i] != FAIL; i++)
		{
			if (i > 0)
				appendStringInfoChar(&rule_str, ' ');
			appendStringInfo(&rule_str, "%d", kw->Output[i]);
		}
		appendStringInfo(&rule_str, " -1 %d %d", kw->Type, kw->Weight);
	}

	appendStringInfo(result, ", \"rule_id\": " INT64_FORMAT, kw->rule_id);
	appendStringInfoString(result, ", \"rule_string\": ");
	append_json_string(result, rule_str.len > 0 ? rule_str.data : NULL);
	pfree(rule_str.data);
	appendStringInfo(result, ", \"rule_type_code\": %d, \"rule_type\": ", kw->Type);
	append_json_string(result, debug_rule_type_name(kw->Type));
	appendStringInfo(result, ", \"rule_weight\": %d", kw->Weight);
}

/* Emit every lexical interpretation that the standardizer considered. */
static void
debug_append_input_tokens_json(StringInfo result, const STAND_PARAM *stand_param)
{
	bool need_comma = false;

	appendStringInfoString(result, "\"input_tokens\":[");
	for (int lex_pos = FIRST_LEX_POS; lex_pos < stand_param->LexNum; lex_pos++)
	{
		const char *input_word = stand_param->lex_vector[lex_pos].Text;

		for (DEF *definition = stand_param->lex_vector[lex_pos].DefList; definition;
		     definition = definition->Next)
		{
			const char *input_token = debug_safe_input_symbol_name(definition->Type);
			const char *mapped_word = debug_effective_standardized_word(definition, input_word);

			if (!mapped_word)
				continue;

			if (need_comma)
				appendStringInfoChar(result, ',');

			appendStringInfo(result, "{\"pos\": %d,\"word\":", lex_pos);
			append_json_string(result, input_word);
			appendStringInfoString(result, ",\"stdword\":");
			append_json_string(result, mapped_word);
			appendStringInfoString(result, ",\"token\":");
			append_json_string(result, input_token);
			appendStringInfo(result, ",\"token-code\": %d}", definition->Type);
			elog(DEBUG2,
			     "\t(%d) stdword: %s, tok: %d (%s)\n",
			     lex_pos,
			     mapped_word,
			     definition->Type,
			     input_token);
			need_comma = true;
		}
	}
	appendStringInfoChar(result, ']');
}

/*
 * Build the emitted rule token list and the compact input/output sequences
 * used for rule-table lookup. Sparse candidates remain visible in the debug
 * output, but the returned flag lets the caller suppress untrustworthy lookup.
 */
static bool
debug_append_candidate_rule_tokens_json(StringInfo result,
					StringInfo rule_in,
					StringInfo rule_out,
					const STAND_PARAM *stand_param,
					const STZ *candidate)
{
	bool need_comma = false;
	bool candidate_has_sparse_tokens = false;

	resetStringInfo(rule_in);
	resetStringInfo(rule_out);
	appendStringInfoString(result, "\"rule_tokens\":[");
	for (int lex_pos = FIRST_LEX_POS; lex_pos < stand_param->LexNum; lex_pos++)
	{
		DEF *definition = candidate->definitions[lex_pos];
		SYMB output_symbol = candidate->output[lex_pos];
		const char *input_word = stand_param->lex_vector[lex_pos].Text;
		const char *input_token;
		const char *mapped_word;
		const char *output_token;

		/*
		 * Debug output should never crash the backend if a candidate has
		 * a sparse definition array or an unset token text.
		 */
		if (!definition || !input_word)
		{
			candidate_has_sparse_tokens = true;
			continue;
		}

		input_token = debug_safe_input_symbol_name(definition->Type);
		mapped_word = debug_effective_standardized_word(definition, input_word);
		output_token = debug_safe_output_symbol_name(output_symbol);

		if (need_comma)
		{
			appendStringInfoChar(result, ',');
			appendStringInfoChar(rule_in, ' ');
			appendStringInfoChar(rule_out, ' ');
		}
		appendStringInfo(rule_in, "%d", definition->Type);
		appendStringInfo(rule_out, "%d", output_symbol);

		appendStringInfo(
		    result, "{\"pos\": %d,\"input-token-code\": %d,\"input-token\": ", lex_pos, definition->Type);
		append_json_string(result, input_token);
		appendStringInfoString(result, ",\"input-word\": ");
		append_json_string(result, input_word);
		appendStringInfoString(result, ",\"mapped-word\": ");
		append_json_string(result, mapped_word);
		appendStringInfo(result, ",\"output-token-code\": %d,\"output-token\": ", output_symbol);
		append_json_string(result, output_token);
		appendStringInfoChar(result, '}');
		elog(DEBUG2,
		     "\t(%d) Input %d (%s) text %s mapped to output %d (%s)\n",
		     lex_pos,
		     definition->Type,
		     input_token,
		     mapped_word,
		     output_symbol,
		     output_token);
		need_comma = true;
		if (output_symbol == FAIL)
			break;
	}
	appendStringInfoChar(result, ']');
	return candidate_has_sparse_tokens;
}

static void
debug_append_candidate_rule_info(StringInfo result,
				 StringInfo rule_stub,
				 StringInfo rule_in,
				 StringInfo rule_out,
				 const STZ *candidate)
{
	resetStringInfo(rule_stub);
	appendStringInfo(rule_stub, "%s -1 %s -1 %%", rule_in->data, rule_out->data);
	appendStringInfoString(result, ", \"rule_stub_string\": ");
	append_json_string(result, rule_stub->data);
	debug_append_rule_metadata(result, candidate->build_key);
}

typedef struct StdAddrField {
	const char *json_name;
	size_t offset;
} StdAddrField;

/*
 * Keep the debug JSON and composite tuple materialization in lockstep by
 * describing the STDADDR layout once, next to the code that emits it.
 */
static const StdAddrField stdaddr_fields[] = {
    {"building", offsetof(STDADDR, building)},
    {"house_num", offsetof(STDADDR, house_num)},
    {"predir", offsetof(STDADDR, predir)},
    {"qual", offsetof(STDADDR, qual)},
    {"pretype", offsetof(STDADDR, pretype)},
    {"name", offsetof(STDADDR, name)},
    {"suftype", offsetof(STDADDR, suftype)},
    {"sufdir", offsetof(STDADDR, sufdir)},
    {"ruralroute", offsetof(STDADDR, ruralroute)},
    {"extra", offsetof(STDADDR, extra)},
    {"city", offsetof(STDADDR, city)},
    {"state", offsetof(STDADDR, state)},
    {"country", offsetof(STDADDR, country)},
    {"postcode", offsetof(STDADDR, postcode)},
    {"box", offsetof(STDADDR, box)},
    {"unit", offsetof(STDADDR, unit)},
};

static const char *
stdaddr_field_value(const STDADDR *stdaddr, size_t offset)
{
	const char *const *field_value;
	const char *canonical_country;

	if (!stdaddr)
		return NULL;

	field_value = (const char *const *)((const char *)stdaddr + offset);
	if (offset == offsetof(STDADDR, country) && *field_value)
	{
		canonical_country = country_code_from_name(*field_value);
		if (canonical_country)
			return canonical_country;
	}

	return *field_value;
}

/* Render the normalized address in the same field order as tuple output. */
static void
append_debug_stdaddr_json(StringInfo result, const STDADDR *stdaddr)
{
	bool need_comma = false;

	appendStringInfoString(result, ",\"stdaddr\": {");
	for (size_t i = 0; i < lengthof(stdaddr_fields); i++)
	{
		const char *field_value = stdaddr_field_value(stdaddr, stdaddr_fields[i].offset);

		if (need_comma)
			appendStringInfoChar(result, ',');

		appendStringInfo(result, "\"%s\": ", stdaddr_fields[i].json_name);
		append_json_string(result, field_value);
		need_comma = true;
	}
	appendStringInfoChar(result, '}');
}

/*
 * Parse an address-like string with the state hash loaded. parseaddress()
 * rewrites its input buffer, so always hand it a private copy.
 */
static ADDRESS *
parse_address_input(const char *raw_address)
{
	char *parse_input = raw_address ? pstrdup(raw_address) : NULL;
	ADDRESS *parsed_address = parse_address_cstring(parse_input);

	if (parse_input)
		pfree(parse_input);
	return parsed_address;
}

/*
 * Preserve ZIP+4 details from structured parses so callers can reuse the
 * standardized postcode without reparsing the original address text.
 */
static char *
build_postcode_component(const ADDRESS *parsed_address)
{
	if (!parsed_address || !parsed_address->zip || parsed_address->zip[0] == '\0')
		return NULL;

	if (parsed_address->zipplus && parsed_address->zipplus[0] != '\0')
		return psprintf("%s-%s", parsed_address->zip, parsed_address->zipplus);

	return pstrdup(parsed_address->zip);
}

/*
 * Shared input preparation for the one-string SQL entry points. It returns the
 * parsed ADDRESS, materializes the micro string, and optionally renders a
 * macro display string for debug output.
 */
static ADDRESS *
parse_address_wrapper_input(const char *raw_address, char **micro_out, StringInfo macro_out)
{
	ADDRESS *parsed_address = parse_address_input(raw_address);

	if (parsed_address->street2)
		ereport(ERROR,
			(errcode(ERRCODE_INVALID_PARAMETER_VALUE),
			 errmsg("standardize_address cannot standardize an intersection")));
	if (!parsed_address->address1)
		ereport(ERROR,
			(errcode(ERRCODE_INVALID_PARAMETER_VALUE),
			 errmsg("standardize_address could not parse the address into components")));

	*micro_out = pstrdup(parsed_address->address1);
	if (macro_out)
	{
		char *postcode = build_postcode_component(parsed_address);
		const char *components[] = {
		    parsed_address->city,
		    parsed_address->st,
		    postcode,
		    parsed_address->cc,
		};

		resetStringInfo(macro_out);
		for (size_t i = 0; i < lengthof(components); i++)
		{
			if (components[i] && components[i][0] != '\0')
				appendStringInfo(macro_out, "%s,", components[i]);
		}
		if (postcode)
			pfree(postcode);
	}
	return parsed_address;
}

/*
 * The explicit SQL macro argument models city/state/postcode text, not a full
 * address. parseaddress() mostly gives us that split already, but when a city
 * prefix is mistaken for address1 (for example "ST PAUL, MN 55105"), fold it
 * back into the city component. Also ignore parseaddress()'s default country
 * inference here, because the caller did not supply a country field.
 */
static ADDRESS *
parse_macro_input(const char *raw_macro)
{
	ADDRESS *parsed_macro = parse_address_input(raw_macro);
	bool has_macro_tail =
	    (parsed_macro->st && parsed_macro->st[0] != '\0') || (parsed_macro->zip && parsed_macro->zip[0] != '\0');

	if (has_macro_tail && parsed_macro->address1 && parsed_macro->address1[0] != '\0' && !parsed_macro->num &&
	    !parsed_macro->street && !parsed_macro->street2)
	{
		parsed_macro->city = (parsed_macro->city && parsed_macro->city[0] != '\0')
					 ? psprintf("%s %s", parsed_macro->address1, parsed_macro->city)
					 : pstrdup(parsed_macro->address1);
		parsed_macro->address1 = NULL;
	}
	else if (!has_macro_tail && parsed_macro->address1 && parsed_macro->address1[0] != '\0' && !parsed_macro->num &&
		 !parsed_macro->street && !parsed_macro->street2)
	{
		parsed_macro->city = (parsed_macro->city && parsed_macro->city[0] != '\0')
					 ? psprintf("%s, %s", parsed_macro->address1, parsed_macro->city)
					 : pstrdup(parsed_macro->address1);
		parsed_macro->address1 = NULL;
	}

	/*
	 * State/postcode-only macros can still surface a 2-letter state code in
	 * the city slot. Promote only 2-letter codes so city-only macros such as
	 * "Boston 02109" stay in the city component.
	 */
	if ((!parsed_macro->st || parsed_macro->st[0] == '\0') && parsed_macro->zip && parsed_macro->zip[0] != '\0')
	{
		if (parsed_macro->city && strlen(parsed_macro->city) == 2)
		{
			parsed_macro->st = parsed_macro->city;
			parsed_macro->city = NULL;
		}
		else if (parsed_macro->address1 && strlen(parsed_macro->address1) == 2 && !parsed_macro->num &&
			 !parsed_macro->street && !parsed_macro->street2)
		{
			parsed_macro->st = parsed_macro->address1;
			parsed_macro->address1 = NULL;
		}
	}

	if (!parsed_macro->explicit_country)
		parsed_macro->cc = NULL;
	return parsed_macro;
}

/*
 * Standardize a caller-supplied macro string. Brazilian gazetteers carry
 * their own municipality, state, and nation entries, so pass the raw macro
 * straight to std_standardize_mm() instead of running the US/CA parser.
 */
static bool
should_use_raw_macro(const STANDARDIZER *std)
{
	return std_gazetteer_has_nation(std, "BRASIL") && !std_gazetteer_has_nation(std, "USA") &&
	       !std_gazetteer_has_nation(std, "UNITED STATES") && !std_gazetteer_has_nation(std, "CANADA");
}

static STDADDR *
standardize_macro_input(STANDARDIZER *std, char *micro, char *macro)
{
	if (macro && macro[0] != '\0' && !should_use_raw_macro(std))
	{
		ADDRESS *parsed_macro = parse_macro_input(macro);
		char *postcode = build_postcode_component(parsed_macro);
		STDADDR *stdaddr;

		elog(DEBUG2, "%s: calling std_standardize('%s', ... parsed macro)", __func__, micro);
		stdaddr =
		    std_standardize(std, micro, parsed_macro->city, parsed_macro->st, postcode, parsed_macro->cc, 0);
		if (postcode)
			pfree(postcode);
		return stdaddr;
	}

	elog(DEBUG2, "%s: calling std_standardize_mm('%s', '%s')", __func__, micro, macro ? macro : "");
	return std_standardize_mm(std, micro, macro, 0);
}

/*
 * Diagnostic entry point that returns tokenization, rule matching, and the
 * final standardized address for either split or one-line input.
 */
PG_FUNCTION_INFO_V1(debug_standardize_address);

Datum
debug_standardize_address(PG_FUNCTION_ARGS)
{
	STANDARDIZER *std;
	char *lextab;
	char *gaztab;
	char *rultab;
	char *micro;
	StringInfo macro = makeStringInfo();
	STDADDR *stdaddr;
	ADDRESS *parsed_address = NULL;
	StringInfo result = makeStringInfo();

	elog(DEBUG2, "Start %s", __func__);
	initStringInfo(result);

	appendStringInfoChar(result, '{');

	if (PG_ARGISNULL(0) || PG_ARGISNULL(1) || PG_ARGISNULL(2) || PG_ARGISNULL(3))
		PG_RETURN_NULL();

	lextab = text_to_cstring(PG_GETARG_TEXT_P(0));
	gaztab = text_to_cstring(PG_GETARG_TEXT_P(1));
	rultab = text_to_cstring(PG_GETARG_TEXT_P(2));
	micro = text_to_cstring(PG_GETARG_TEXT_P(3));

	if ((PG_NARGS() > 4) && (!PG_ARGISNULL(4)))
		appendStringInfoString(macro, text_to_cstring(PG_GETARG_TEXT_P(4)));
	else
		parsed_address = parse_address_wrapper_input(micro, &micro, macro);

	appendStringInfoString(result, "\"micro\":");
	append_json_string(result, micro);
	appendStringInfoString(result, ",\"macro\":");
	append_json_string(result, macro->data);
	appendStringInfoChar(result, ',');

	std = GetStdUsingFCInfo(fcinfo, lextab, gaztab, rultab);
	if (!std)
		ereport(ERROR, (errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not create address standardizer")));

	if (parsed_address)
	{
		char *postcode = build_postcode_component(parsed_address);

		elog(DEBUG2, "%s: calling std_standardize('%s', ...)", __func__, micro);
		stdaddr = std_standardize(
		    std, micro, parsed_address->city, parsed_address->st, postcode, parsed_address->cc, 0);
		if (postcode)
			pfree(postcode);
	}
	else
	{
		stdaddr = standardize_macro_input(std, micro, macro->data);
	}

	{
		bool need_rule_comma = false;
		STAND_PARAM *stand_param = std->misc_stand;

		elog(DEBUG2, "%s back from fetch_stdaddr", __func__);
		if (stand_param)
		{
			elog(DEBUG2, "Input tokenization candidates:\n");
			debug_append_input_tokens_json(result, stand_param);
		}
		else
		{
			appendStringInfoString(result, "\"input_tokens\":[]");
		}

		appendStringInfoString(result, ", \"rules\":[");
		if (stand_param && stdaddr && stand_param->stz_info && stand_param->stz_info->stz_list_size > 0)
		{
			STZ_PARAM *stz_info = stand_param->stz_info;
			STZ **stz_list = stz_info->stz_array;
			int stz_count = stz_info->stz_list_size;
			StringInfoData rule_in;
			StringInfoData rule_out;
			StringInfoData rule_stub;

			initStringInfo(&rule_in);
			initStringInfo(&rule_out);
			initStringInfo(&rule_stub);

			for (int stz_no = 0; stz_no < stz_count; stz_no++)
			{
				bool candidate_has_sparse_tokens;
				STZ *candidate = stz_list[stz_no];

				if (need_rule_comma)
					appendStringInfoChar(result, ',');

				need_rule_comma = true;

				elog(DEBUG2, "Raw standardization %d with score %f:\n", stz_no, candidate->score);
				appendStringInfo(result, "{\"score\": %f,", candidate->score);
				appendStringInfo(result, "\"raw_score\": %f,", candidate->raw_score);
				appendStringInfo(result, "\"no\": %d,", stz_no);

				candidate_has_sparse_tokens = debug_append_candidate_rule_tokens_json(
				    result, &rule_in, &rule_out, stand_param, candidate);
				if (!candidate_has_sparse_tokens)
				{
					debug_append_candidate_rule_info(
					    result, &rule_stub, &rule_in, &rule_out, candidate);
				}
				else
				{
					appendStringInfoString(result,
							       ", \"rule_stub_string\": null"
							       ", \"rule_id\": null"
							       ", \"rule_string\": null"
							       ", \"rule_type_code\": null"
							       ", \"rule_type\": null"
							       ", \"rule_weight\": null");
				}

				appendStringInfoChar(result, '}');
			}
		}
	}
	appendStringInfoChar(result, ']');
	elog(DEBUG2, "%s: setup values json", __func__);
	append_debug_stdaddr_json(result, stdaddr);
	stdaddr_free(stdaddr);
	appendStringInfoChar(result, '}');
	PG_RETURN_TEXT_P(cstring_to_text_with_len(result->data, result->len));
}

/* Mirror stdaddr_fields when materializing the SQL composite result. */
static void
fill_stdaddr_values(char **values, const STDADDR *stdaddr)
{
	for (size_t i = 0; i < lengthof(stdaddr_fields); i++)
	{
		const char *field_value = stdaddr_field_value(stdaddr, stdaddr_fields[i].offset);

		values[i] = field_value ? pstrdup(field_value) : NULL;
	}
}

/*
 * The signature for standardize_address follows. The lextab, gaztab and
 * rultab should not change once the reference has been standardized and
 * the same tables must be used for a geocode request as were used on the
 * reference set or the matching will get degraded.
 *
 *   select * from standardize_address(
 *       lextab text,  -- name of table of view
 *       gaztab text,  -- name of table or view
 *       rultab text,  -- name of table of view
 *       micro text,   -- '123 main st'
 *       macro text);  -- 'boston ma 01002'
 *
 * If you want to standardize a whole table then call it like:
 *
 *   insert into stdaddr (...)
 *       select (std).* from (
 *           select standardize_address(
 *               'lextab', 'gaztab', 'rultab', micro, macro) as std
 *             from table_to_standardize) as foo;
 *
 * The structure of the lextab and gaztab tables of views must be:
 *
 *    seq int4
 *    word text
 *    stdword text
 *    token int4
 *
 * the rultab table or view must have columns:
 *
 *    rule text
 */
PG_FUNCTION_INFO_V1(standardize_address);

Datum
standardize_address(PG_FUNCTION_ARGS)
{
	TupleDesc tuple_desc;
	AttInMetadata *attinmeta;
	STANDARDIZER *std;
	char *lextab;
	char *gaztab;
	char *rultab;
	char *micro;
	char *macro;
	Datum result;
	STDADDR *stdaddr;
	char **values;
	HeapTuple tuple;

	DBG("Start standardize_address");

	lextab = text_to_cstring(PG_GETARG_TEXT_P(0));
	gaztab = text_to_cstring(PG_GETARG_TEXT_P(1));
	rultab = text_to_cstring(PG_GETARG_TEXT_P(2));
	micro = text_to_cstring(PG_GETARG_TEXT_P(3));
	macro = text_to_cstring(PG_GETARG_TEXT_P(4));

	DBG("calling RelationNameGetTupleDesc");
	if (get_call_result_type(fcinfo, NULL, &tuple_desc) != TYPEFUNC_COMPOSITE)
		ereport(ERROR,
			(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
			 errmsg("function returning record called in context that cannot accept type record")));

	BlessTupleDesc(tuple_desc);
	attinmeta = TupleDescGetAttInMetadata(tuple_desc);

	DBG("calling GetStdUsingFCInfo(fcinfo, '%s', '%s', '%s')", lextab, gaztab, rultab);
	std = GetStdUsingFCInfo(fcinfo, lextab, gaztab, rultab);
	if (!std)
		ereport(ERROR, (errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not create address standardizer")));

	stdaddr = standardize_macro_input(std, micro, macro);

	DBG("back from fetch_stdaddr");

	values = (char **)palloc0(16 * sizeof(char *));
	DBG("setup values array for natts=%d", tuple_desc->natts);
	fill_stdaddr_values(values, stdaddr);

	DBG("calling heap_form_tuple");
	tuple = BuildTupleFromCStrings(attinmeta, values);

	DBG("calling HeapTupleGetDatum");
	result = HeapTupleGetDatum(tuple);

	DBG("freeing values, nulls, and stdaddr");
	stdaddr_free(stdaddr);

	DBG("returning standardized result");
	PG_RETURN_DATUM(result);
}

/*
 * One-line standardization entry point. Parse the raw address first so the
 * structured postcode and country can be preserved during normalization.
 */
PG_FUNCTION_INFO_V1(standardize_address1);

Datum
standardize_address1(PG_FUNCTION_ARGS)
{
	TupleDesc tuple_desc;
	AttInMetadata *attinmeta;
	STANDARDIZER *std;
	char *lextab;
	char *gaztab;
	char *rultab;
	char *addr;
	char *micro;
	Datum result;
	STDADDR *stdaddr;
	char **values;
	HeapTuple tuple;
	ADDRESS *parsed_address;
	char *postcode;

	DBG("Start standardize_address");

	lextab = text_to_cstring(PG_GETARG_TEXT_P(0));
	gaztab = text_to_cstring(PG_GETARG_TEXT_P(1));
	rultab = text_to_cstring(PG_GETARG_TEXT_P(2));
	addr = text_to_cstring(PG_GETARG_TEXT_P(3));

	DBG("calling RelationNameGetTupleDesc");
	if (get_call_result_type(fcinfo, NULL, &tuple_desc) != TYPEFUNC_COMPOSITE)
		ereport(ERROR,
			(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
			 errmsg("function returning record called in context that cannot accept type record")));

	BlessTupleDesc(tuple_desc);
	attinmeta = TupleDescGetAttInMetadata(tuple_desc);

	parsed_address = parse_address_wrapper_input(addr, &micro, NULL);
	postcode = build_postcode_component(parsed_address);

	DBG("calling GetStdUsingFCInfo(fcinfo, '%s', '%s', '%s')", lextab, gaztab, rultab);
	std = GetStdUsingFCInfo(fcinfo, lextab, gaztab, rultab);
	if (!std)
		ereport(ERROR, (errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not create address standardizer")));

	DBG("calling std_standardize('%s', ...)", micro);
	stdaddr =
	    std_standardize(std, micro, parsed_address->city, parsed_address->st, postcode, parsed_address->cc, 0);

	DBG("back from fetch_stdaddr");

	values = (char **)palloc0(16 * sizeof(char *));
	DBG("setup values array for natts=%d", tuple_desc->natts);
	fill_stdaddr_values(values, stdaddr);

	DBG("calling heap_form_tuple");
	tuple = BuildTupleFromCStrings(attinmeta, values);

	DBG("calling HeapTupleGetDatum");
	result = HeapTupleGetDatum(tuple);

	DBG("freeing values, nulls, and stdaddr");
	stdaddr_free(stdaddr);

	DBG("returning standardized result");
	PG_RETURN_DATUM(result);
}
