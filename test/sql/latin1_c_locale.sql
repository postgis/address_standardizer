SET client_encoding = 'UTF8';

CREATE EXTENSION address_standardizer;
CREATE EXTENSION address_standardizer_data_br;

DO $latin1_c_locale$
DECLARE
	standardized stdaddr;
BEGIN
	IF current_setting('server_encoding') <> 'LATIN1' THEN
		RAISE EXCEPTION 'LATIN1 scanner test is running in the wrong database';
	END IF;
	IF NOT EXISTS (
		SELECT 1 FROM br_lex
		WHERE word = 'BALNEÁRIO' AND stdword = 'BALNEARIO'
	) THEN
		RAISE EXCEPTION 'UTF8 BR lexicon row was not loaded without mojibake';
	END IF;

	standardized := standardize_address(
		'br_lex', 'br_gaz', 'br_rules',
		'Rua Açucena, 100', 'São Paulo, SP');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '100'
	   OR standardized.pretype IS DISTINCT FROM 'RUA'
	   OR standardized.name IS DISTINCT FROM 'AÇUCENA'
	   OR standardized.city IS DISTINCT FROM 'SAO PAULO' THEN
		RAISE EXCEPTION 'LATIN1 C-locale Portuguese address was not standardized';
	END IF;

	-- ASCII remains on the same portable path.
	standardized := standardize_address(
		'br_lex', 'br_gaz', 'br_rules',
		'Rua Acucena, 100', 'Sao Paulo, SP');
	IF standardized IS NULL
	   OR standardized.name IS DISTINCT FROM 'ACUCENA'
	   OR standardized.city IS DISTINCT FROM 'SAO PAULO' THEN
		RAISE EXCEPTION 'LATIN1 scanner changed ASCII input';
	END IF;

	-- LATIN1 non-breaking space (0xA0) must remain a valid state boundary.
	IF (parse_address('1 Main St, Boston' || chr(160) || 'MA 02109')).state IS DISTINCT FROM 'MA' THEN
		RAISE EXCEPTION 'LATIN1 NBSP before state abbreviation was rejected';
	END IF;

	-- LATIN1 middle dot (0xB7) must remain a valid state boundary.
	IF (parse_address('1 Main St, Boston' || chr(183) || 'MA 02109')).city IS DISTINCT FROM 'Boston'
	   OR (parse_address('1 Main St, Boston' || chr(183) || 'MA 02109')).state IS DISTINCT FROM 'MA' THEN
		RAISE EXCEPTION 'LATIN1 middle dot before state abbreviation was rejected';
	END IF;

	-- LATIN1 fraction/superscript/micro suffixes (e.g. 1/2 = 0xBD) must be preserved.
	IF (parse_address('123 Main St #' || chr(189))).address1 IS DISTINCT FROM ('123 Main St #' || chr(189)) THEN
		RAISE EXCEPTION 'LATIN1 numeric suffix was stripped from address1';
	END IF;

	-- strip_explicit_country() converts LATIN1 to UTF-8 at the boundary too.
	IF strip_explicit_country('1 Main St, Boston, MA 02108 United' || chr(160) || 'States')
	   IS DISTINCT FROM '1 Main St, Boston, MA 02108' THEN
		RAISE EXCEPTION 'LATIN1 strip_explicit_country() failed on NBSP country';
	END IF;
END
$latin1_c_locale$;
