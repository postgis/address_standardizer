CREATE TEMP TABLE scanner_lex (
	id integer,
	seq integer,
	word text,
	stdword text,
	token integer
);

INSERT INTO scanner_lex VALUES (1, 1, 'ST', 'STREET', 2);

CREATE TEMP TABLE scanner_gaz (
	id integer,
	seq integer,
	word text,
	stdword text,
	token integer
);

CREATE TEMP TABLE scanner_rules (
	id integer,
	rule text
);

INSERT INTO scanner_rules VALUES (1, '0 1 -1 1 5 -1 1 7');

-- A caller may supply its own temporary lexicon. Reject an input token equal
-- to the allocated gamma row count before it can index the transducer.
INSERT INTO scanner_lex VALUES (2, 1, 'ST', 'STREET', 2147483647);
DO $lexicon_token_bounds$
BEGIN
	PERFORM standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules', '1 ST', '');
END
$lexicon_token_bounds$;
DELETE FROM scanner_lex WHERE id = 2;

DO $scanner_bounds$
DECLARE
	standardized stdaddr;
BEGIN
	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 254), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM repeat('A', 254) THEN
		RAISE EXCEPTION 'scanner changed a 254-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 255), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM repeat('A', 255) THEN
		RAISE EXCEPTION 'scanner changed a 255-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 256), '');
	IF NOT (standardized IS NULL) THEN
		RAISE EXCEPTION 'scanner accepted a 256-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 300), '');
	IF NOT (standardized IS NULL) THEN
		RAISE EXCEPTION 'scanner accepted a 300-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 MAIN' || repeat(' ', 300), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM 'MAIN' THEN
		RAISE EXCEPTION 'scanner changed an address with trailing spaces';
	END IF;

	-- NFC can expand some combining characters; a fitting expansion survives.
	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ABC' || repeat(U&'\0344', 40), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR octet_length(standardized.name) IS DISTINCT FROM 163 THEN
		RAISE EXCEPTION 'scanner changed a fitting NFC expansion';
	END IF;

	-- The same character can expand past MAXSTRLEN after scanning. Reject it
	-- instead of silently truncating the normalized token.
	BEGIN
		PERFORM standardize_address(
			'scanner_lex', 'scanner_gaz', 'scanner_rules',
			'1 ABC' || repeat(U&'\0344', 100), '');
		RAISE EXCEPTION 'scanner accepted an oversized NFC expansion';
	EXCEPTION
		WHEN OTHERS THEN
			IF SQLERRM <> 'normalized token exceeds maximum length' THEN
				RAISE;
			END IF;
	END;
END
$scanner_bounds$;

SELECT 'scanner_bounds_ok';

CREATE TEMP TABLE t_long_rule(id serial, rule text);
INSERT INTO t_long_rule(rule)
SELECT string_agg('1', ' ')
FROM generate_series(1, 130);

DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('us_lex', 'us_gaz', 't_long_rule', '1 Main St', 'Boston, MA');
	EXCEPTION WHEN OTHERS THEN
		IF SQLERRM <> 'could not load rules table "t_long_rule"' THEN
			RAISE;
		END IF;
		rejected := true;
		RAISE NOTICE 'long-rule: %', SQLERRM;
	END;

	IF NOT rejected THEN
		RAISE EXCEPTION 'oversized rule was accepted';
	END IF;
END
$$;

CREATE TEMP TABLE t_bad_rule_type(id serial, rule text);
INSERT INTO t_bad_rule_type(rule) VALUES ('1 -1 5 -1 5 0');
DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('us_lex', 'us_gaz', 't_bad_rule_type', '1 Main St', 'Boston, MA');
	EXCEPTION WHEN OTHERS THEN
		rejected := true;
		RAISE NOTICE 'bad-rule-type: %', SQLERRM;
	END;

	IF NOT rejected THEN
		RAISE EXCEPTION 'invalid rule type was accepted';
	END IF;
END
$$;

DO $long_house_number$
DECLARE
	standardized stdaddr;
BEGIN
	standardized := standardize_address(
		'us_lex', 'us_gaz', 'us_rules', repeat('0', 249) || ' Main St', 'Boston MA 02101');
	IF standardized IS NULL OR standardized.house_num IS DISTINCT FROM '0' THEN
		RAISE EXCEPTION 'long house number was not safely truncated: %', standardized;
	END IF;
END
$long_house_number$;

CREATE TEMP TABLE t_rule_128 AS SELECT id, rule FROM us_rules;
INSERT INTO t_rule_128(id, rule)
SELECT 99999, repeat('1 ', 62) || '-1 ' || repeat('5 ', 62) || '-1 2 7';

SELECT house_num
FROM standardize_address('us_lex', 'us_gaz', 't_rule_128', '1 Main St', 'Boston, MA');

SELECT house_num, suftype, city, state
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 61) || 'ST', 'BOSTON MA');

SELECT house_num, unit, city, state
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 60) || 'STE 9A', 'BOSTON MA');

SELECT standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 62) || 'ST', 'BOSTON MA') IS NULL AS words_64_rejected;

SELECT standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    (SELECT string_agg(i::text, ' ') FROM generate_series(1, 64) i),
    'BOSTON MA') IS NULL AS numbers_64_rejected;

-- Previous 263-byte exponential hang input now finishes promptly under the composition cap.
SET statement_timeout = '1s';
DO $interrupt_check$
DECLARE
	t0 timestamptz := clock_timestamp();
	elapsed interval;
BEGIN
	PERFORM standardize_address(
		'us_lex', 'us_gaz', 'us_rules',
		'ONE YTIPMA0 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRON00 YTPIMA ST STE ?9WESTONE YTIPMA0 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRON00 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRO VIRON, A=, PIMA ST STE ?9WEST VIRON\UCSON, A&');
	elapsed := clock_timestamp() - t0;
	IF elapsed > interval '1 second' THEN
		RAISE EXCEPTION 'exponential input took too long: %', elapsed;
	END IF;
EXCEPTION
	WHEN query_canceled THEN
		elapsed := clock_timestamp() - t0;
		IF elapsed > interval '5 seconds' THEN
			RAISE EXCEPTION 'interrupt cancellation took too long: %', elapsed;
		END IF;
END
$interrupt_check$;
RESET statement_timeout;

SELECT house_num, name, suftype
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA');

-- NULL lexicon/gazetteer/rule columns must be rejected cleanly without crashing.
CREATE TEMP TABLE t_null_lex(seq int4, word text, stdword text, token int4);
INSERT INTO t_null_lex VALUES (1, NULL, 'MAIN', 1);
DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('t_null_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA');
	EXCEPTION WHEN OTHERS THEN
		rejected := true;
	END;
	IF NOT rejected THEN
		RAISE EXCEPTION 'NULL lexicon word was accepted';
	END IF;
END
$$;

CREATE TEMP TABLE t_null_stdword(seq int4, word text, stdword text, token int4);
INSERT INTO t_null_stdword VALUES (1, 'MAIN', NULL, 1);
DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('t_null_stdword', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA');
	EXCEPTION WHEN OTHERS THEN
		rejected := true;
	END;
	IF NOT rejected THEN
		RAISE EXCEPTION 'NULL lexicon stdword was accepted';
	END IF;
END
$$;

CREATE TEMP TABLE t_null_rule(id serial, rule text);
INSERT INTO t_null_rule(rule) VALUES (NULL);
DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('us_lex', 'us_gaz', 't_null_rule', '1 MAIN ST', 'BOSTON MA');
	EXCEPTION WHEN OTHERS THEN
		rejected := true;
	END;
	IF NOT rejected THEN
		RAISE EXCEPTION 'NULL rule was accepted';
	END IF;
END
$$;

-- Debug JSON must stay valid for lowercase, quotes, backslashes, and failed micro passes.
SELECT
	(debug_standardize_address('us_lex', 'us_gaz', 'us_rules', '1 main st', 'boston ma')::jsonb)->>'micro' AS dbg_micro,
	jsonb_array_length((debug_standardize_address('us_lex', 'us_gaz', 'us_rules', '1 ' || repeat('MAIN ', 62) || 'ST', 'BOSTON MA')::jsonb)->'rules') AS dbg_failed_rules,
	(debug_standardize_address('us_lex', 'us_gaz', 'us_rules', '123 Main St', 'Boston, MA 02109-1234')::jsonb)->'stdaddr'->>'postcode' AS dbg_zip4,
	(debug_standardize_address('us_lex', 'us_gaz', 'us_rules', '1 "quoted" \\ st', 'boston ma')::jsonb) IS NOT NULL AS dbg_escaped_json_ok;

-- Long trailing alphabetic input must not trigger quadratic country scanning.
DO $long_country_scan$
DECLARE
	t0 timestamptz := clock_timestamp();
	res text;
BEGIN
	res := strip_explicit_country(repeat('a ', 40000) || '!');
	IF clock_timestamp() - t0 > interval '500 milliseconds' THEN
		RAISE EXCEPTION 'strip_explicit_country took too long: %', clock_timestamp() - t0;
	END IF;
	IF octet_length(res) <> 80001 THEN
		RAISE EXCEPTION 'unexpected strip_explicit_country output length: %', octet_length(res);
	END IF;
	t0 := clock_timestamp();
	PERFORM parse_address(repeat('a ', 40000) || '!');
	IF clock_timestamp() - t0 > interval '1 second' THEN
		RAISE EXCEPTION 'parse_address took too long: %', clock_timestamp() - t0;
	END IF;
END
$long_country_scan$;

-- Table-reading functions must be STABLE and respect relcache invalidation.
SELECT proname, provolatile
FROM pg_proc
WHERE proname IN ('standardize_address', 'debug_standardize_address')
ORDER BY proname, pronargs;

CREATE TEMP TABLE t_cache_lex AS TABLE us_lex;
CREATE TEMP TABLE t_cache_gaz AS TABLE us_gaz;
CREATE TEMP TABLE t_cache_rules AS TABLE us_rules;
CREATE FUNCTION pg_temp.cache_probe_name() RETURNS text LANGUAGE plpgsql STABLE AS $$
DECLARE
    r text;
BEGIN
    SELECT name INTO r FROM standardize_address('t_cache_lex', 't_cache_gaz', 't_cache_rules', '1 ZZCACHE ST', 'BOSTON MA');
    RETURN r;
END;
$$;
INSERT INTO t_cache_lex (seq, word, stdword, token) VALUES (1, 'ZZCACHE', 'FIRSTWORD', 1);
SELECT pg_temp.cache_probe_name() AS cache_before;
TRUNCATE t_cache_lex;
INSERT INTO t_cache_lex (seq, word, stdword, token) VALUES (1, 'ZZCACHE', 'SECONDWORD', 1);
SELECT pg_temp.cache_probe_name() AS cache_after;

-- State/country disambiguation, Labrador spelling, lat/lon bounds, and intersection cleanup.
SELECT city, state, zip, country FROM parse_address('100 Main St, Indiana, PA 15701');
SELECT city, state, zip, country FROM parse_address('100 Main St, Ontario, CA 91762');
SELECT city, state, zip, country FROM parse_address('100 Main St, Ontario, CA');
SELECT city, state, zip, country FROM parse_address('100 Main St, Boston, MA USA');
SELECT city, state, zip, country FROM parse_address('Boston, MA USA');
SELECT city, state, zip, country FROM parse_address('100 Main St, San Francisco, CA');
SELECT city, state, zip, country FROM parse_address('100 Main St, Boston, MA 02109, Cote d''Ivoire');
SELECT city, state, zip, country FROM parse_address('100 Main St, Boston, MA, Georgia');
SELECT city, state, zip, country FROM parse_address('100 Main St, Saipan, North Mariana Is 96950');
SELECT city, state, zip, country FROM parse_address('100 Main St, Boston, MA 02109, United Kingdom of Great Britain and Northern Ireland');
SELECT city, state, zip, country FROM parse_address('100 Main St, St Johns, Labrador, NL');
SELECT city, state, zip, country FROM parse_address('100 Main St, St Johns, New Foundland and Labrador');
SELECT num, street, address1, zip FROM parse_address('02138 1234');
SELECT street2 FROM parse_address('1st Ave @ , 2nd St, Boston, MA');
SELECT strip_explicit_country(', USA') AS leading_sep_country;

-- Explicit country and city-only+postcode in 5-arg macro form.
SELECT city, state, postcode, country FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '26 Court Street', 'Boston, MA 02109, France');
SELECT city, state, postcode, country FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '26 Court Street', 'Boston, MA 02109, Germany');
SELECT city, state, postcode FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '26 Court Street', 'Boston 02109');

-- Newline must not silently truncate trailing unit text.
SELECT house_num, name, suftype, unit FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '123 Main St' || E'\n' || 'Apt 4', 'Boston, MA');

-- Multibyte UTF-8 near 255 bytes must stay valid UTF-8.
SELECT octet_length(name) <= 255 AS utf8_bounded, convert_to(name, 'UTF8') IS NOT NULL AS utf8_valid
FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '1 ' || repeat('é', 120) || ' ' || repeat('é', 120), 'Boston, MA');

-- Long zero-prefixed UTF-8 house number must not be bytewise-truncated into invalid UTF-8.
CREATE TEMP TABLE t_long_house_lex (seq int, word text, stdword text, token int);
INSERT INTO t_long_house_lex VALUES (1, 'MAIN', 'MAIN', 1), (2, 'BIGNUM', '0' || repeat(E'\u00e9', 129), 0);
SELECT house_num IS NULL AS oversized_house_dropped
FROM standardize_address('t_long_house_lex', 'us_gaz', 'us_rules', 'BIGNUM MAIN', 'BOSTON MA');

-- Exponential composition input must terminate promptly and fail explicitly at the cap.
SET statement_timeout = '1s';
SELECT standardize_address('us_lex', 'us_gaz', 'us_rules', repeat('ST ', 25), 'BOSTON MA') IS NULL AS exp_comp_rejected;
RESET statement_timeout;

-- US extension must register sequence config dumps like BR does.
SELECT count(*) AS us_seq_dump_count
FROM pg_extension e, unnest(e.extconfig) c
JOIN pg_class cl ON cl.oid = c
WHERE e.extname = 'address_standardizer_data_us'
  AND cl.relkind = 'S'
  AND cl.relname IN ('us_lex_id_seq', 'us_gaz_id_seq', 'us_rules_id_seq');

-- Reject malformed integer tokens, overflow, and tokens after a leading -1 terminator.
CREATE TEMP TABLE t_bad_parse_rule(id serial, rule text);
DO $bad_parse_rules$
DECLARE
	bad_rule text;
	rejected boolean;
BEGIN
	FOREACH bad_rule IN ARRAY ARRAY[
		'1 -1 5 -1 1 17abc',
		'1 -1 5 -1 1 17 abc',
		'1 -1 5 -1 1 4294967313',
		'-1 6'
	] LOOP
		TRUNCATE t_bad_parse_rule;
		INSERT INTO t_bad_parse_rule(rule) VALUES (bad_rule);
		rejected := false;
		BEGIN
			PERFORM standardize_address('us_lex', 'us_gaz', 't_bad_parse_rule', '1 Main St', 'Boston, MA');
		EXCEPTION WHEN OTHERS THEN
			rejected := true;
		END;
		IF NOT rejected THEN
			RAISE EXCEPTION 'malformed rule accepted: %', bad_rule;
		END IF;
	END LOOP;
END
$bad_parse_rules$;

\pset format unaligned
-- Debug rule attribution must report the winning build_key (not first LIKE match)
-- and emit rule_id = -1 for composite multi-rule candidates.
CREATE TEMP TABLE t_dbg_attr_rules(id serial, rule text);
INSERT INTO t_dbg_attr_rules(id, rule) VALUES
	(10, '0 1 -1 1 5 -1 1 16'),
	(20, '0 1 -1 1 5 -1 1 17');
SELECT (r->>'rule_id')::bigint AS win_id, (r->>'rule_weight')::int AS win_weight
FROM jsonb(debug_standardize_address('us_lex', 'us_gaz', 't_dbg_attr_rules', '1 MAIN', '')) AS d,
     jsonb_array_elements(d->'rules') AS r
WHERE (r->>'no')::int = 0;

CREATE TEMP TABLE t_dbg_comp_rules(id serial, rule text);
INSERT INTO t_dbg_comp_rules(id, rule) VALUES
	(1, '0 -1 1 -1 3 17'),
	(2, '1 -1 5 -1 2 17');
SELECT (r->>'rule_id')::bigint AS comp_rule_id
FROM jsonb(debug_standardize_address('us_lex', 'us_gaz', 't_dbg_comp_rules', '1 MAIN', '')) AS d,
     jsonb_array_elements(d->'rules') AS r
WHERE (r->>'no')::int = 0;

CREATE TEMP TABLE t_dbg_text_id_rules(id text, rule text);
INSERT INTO t_dbg_text_id_rules(id, rule) VALUES
	('r01', '0 1 -1 1 5 -1 1 16'),
	('r02', '0 1 -1 1 5 -1 1 17');
SELECT house_num, name, (r->>'rule_id')::bigint AS text_rule_id, r->>'rule_string' AS text_rule_string
FROM standardize_address('us_lex', 'us_gaz', 't_dbg_text_id_rules', '1 MAIN', ''),
     jsonb(debug_standardize_address('us_lex', 'us_gaz', 't_dbg_text_id_rules', '1 MAIN', '')) AS d,
     jsonb_array_elements(d->'rules') AS r
WHERE (r->>'no')::int = 0;

-- Equal-weight ties must follow native integer ORDER BY (2 before 10), not text order.
CREATE TEMP TABLE t_dbg_order_rules(id int, rule text);
INSERT INTO t_dbg_order_rules(id, rule) VALUES
	(10, '0 1 -1 1 0 -1 1 17'),
	(2, '0 1 -1 1 5 -1 1 17');
SELECT house_num, name, building, (r->>'rule_id')::bigint AS order_rule_id
FROM standardize_address('us_lex', 'us_gaz', 't_dbg_order_rules', '1 MAIN', ''),
     jsonb(debug_standardize_address('us_lex', 'us_gaz', 't_dbg_order_rules', '1 MAIN', '')) AS d,
     jsonb_array_elements(d->'rules') AS r
WHERE (r->>'no')::int = 0;

-- Whole-value numeric(12,2) rule IDs preserve integer attribution.
CREATE TEMP TABLE t_dbg_numeric_id_rules(id numeric(12,2), rule text);
INSERT INTO t_dbg_numeric_id_rules(id, rule) VALUES
	(10.00, '0 1 -1 1 5 -1 1 17');
SELECT (r->>'rule_id')::bigint AS numeric_rule_id
FROM jsonb(debug_standardize_address('us_lex', 'us_gaz', 't_dbg_numeric_id_rules', '1 MAIN', '')) AS d,
     jsonb_array_elements(d->'rules') AS r
WHERE (r->>'no')::int = 0;

-- Encoding-aware state boundaries, NB province, ON/CA disambiguation, and # units.
SELECT t.addr, p.city, p.state, p.country, p.zip
FROM (VALUES
	('1 Main St, Criciúma'),
	('1 Main St, Boston—MA 02109'),
	(U&'1 Main St, Boston\202FMA 02109'),
	(U&'1 Main St, Boston\00B7MA 02109'),
	(U&'1 Main St, Toronto\00A0ON, CA'),
	(U&'1 Main St, Boston, MA 02108 United\00A0States'),
	('100 Main St, Moncton, NB'),
	('100 Main St, Toronto, ON, CA'),
	('100 Main St, Ontario, CA')
) AS t(addr)
CROSS JOIN LATERAL parse_address(t.addr) AS p;
SELECT p.city, p.state, p.zip
FROM (VALUES
	(U&'1 Main St, Boston\0085MA 02109'),
	(U&'1 Main St, Boston\1680MA 02109'),
	(U&'1 Main St, Boston\2028MA 02109'),
	(U&'1 Main St, Boston\2029MA 02109'),
	(U&'1 Main St, Boston\3001MA 02109'),
	(U&'1 Main St, Boston\FF0CMA 02109')
) AS t(addr)
CROSS JOIN LATERAL parse_address(t.addr) AS p;
SELECT s.house_num, s.name, s.suftype, s.unit
FROM (VALUES ('123 Main St #A'), ('123 Main St #E')) AS t(addr)
CROSS JOIN LATERAL standardize_address('us_lex', 'us_gaz', 'us_rules', t.addr, 'Boston, MA') AS s;

-- Adding a BRASIL nation alias to a US/CA gazetteer must not trigger raw BR macro mode.
CREATE TEMP VIEW us_gaz_with_brasil AS
	SELECT seq, word, stdword, token FROM us_gaz
	UNION ALL
	SELECT 1, 'BRASIL', 'BRASIL', 12;
SELECT city, state, postcode, country
FROM standardize_address('us_lex', 'us_gaz_with_brasil', 'us_rules', '1 Main St', 'Boston, MA 02108 United States');
\pset format aligned

SELECT 'security_bounds_ok';
-- End of security bounds regression.
