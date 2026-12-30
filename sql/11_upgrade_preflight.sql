-- Refuse IMMUTABLE -> STABLE while persistent objects depend on
-- standardize_address() / debug_standardize_address() (including SQL-body
-- wrappers, operators, and regular views). On pre-4.0 upgrades also reject
-- tables partitioned on parse_address() / strip_explicit_country().
DO $preflight$
DECLARE
    is_pre_40 boolean;
    blocking_objects text;
BEGIN
    SELECT EXISTS (
        SELECT 1 FROM pg_catalog.pg_extension e
        JOIN pg_catalog.pg_depend ed ON ed.refclassid = 'pg_catalog.pg_extension'::pg_catalog.regclass
            AND ed.refobjid = e.oid AND ed.classid = 'pg_catalog.pg_proc'::pg_catalog.regclass AND ed.deptype = 'e'
        JOIN pg_catalog.pg_proc p ON p.oid = ed.objid
        WHERE e.extname = 'address_standardizer' AND p.provolatile = 'i'
            AND p.proname IN ('standardize_address', 'debug_standardize_address')
    ) INTO is_pre_40;

    WITH RECURSIVE target_objs (kind, classid, objid) AS (
        SELECT CASE WHEN p.proname IN ('standardize_address', 'debug_standardize_address') AND p.provolatile = 'i'
                    THEN 'std' ELSE 'parser' END,
               'pg_catalog.pg_proc'::pg_catalog.regclass, p.oid
        FROM pg_catalog.pg_extension e
        JOIN pg_catalog.pg_depend ed ON ed.refclassid = 'pg_catalog.pg_extension'::pg_catalog.regclass
            AND ed.refobjid = e.oid AND ed.classid = 'pg_catalog.pg_proc'::pg_catalog.regclass AND ed.deptype = 'e'
        JOIN pg_catalog.pg_proc p ON p.oid = ed.objid
        WHERE e.extname = 'address_standardizer'
            AND ((p.proname IN ('standardize_address', 'debug_standardize_address') AND p.provolatile = 'i')
                 OR (is_pre_40 AND p.proname IN ('parse_address', 'strip_explicit_country')))
        UNION
        SELECT t.kind,
               CASE WHEN vc.oid IS NOT NULL THEN 'pg_catalog.pg_class'::pg_catalog.regclass ELSE d.classid END,
               CASE WHEN vc.oid IS NOT NULL THEN rw.ev_class ELSE d.objid END
        FROM target_objs t
        JOIN pg_catalog.pg_depend d ON d.refclassid = t.classid AND d.refobjid = t.objid
            AND d.classid IN ('pg_catalog.pg_proc'::pg_catalog.regclass,
                              'pg_catalog.pg_operator'::pg_catalog.regclass,
                              'pg_catalog.pg_rewrite'::pg_catalog.regclass)
        LEFT JOIN pg_catalog.pg_rewrite rw ON d.classid = 'pg_catalog.pg_rewrite'::pg_catalog.regclass AND rw.oid = d.objid
        LEFT JOIN pg_catalog.pg_class vc ON vc.oid = rw.ev_class AND vc.relkind = 'v'
        WHERE d.classid <> 'pg_catalog.pg_rewrite'::pg_catalog.regclass OR vc.oid IS NOT NULL
    ),
    blockers (description) AS (
        SELECT DISTINCT pg_catalog.format('%s %I.%I%s',
            CASE c.relkind WHEN 'p' THEN 'partitioned table' ELSE 'index' END, n.nspname, c.relname,
            CASE WHEN t.kind = 'parser' THEN ' (depends on updated parse_address/strip_explicit_country)' ELSE '' END)
        FROM target_objs t
        JOIN pg_catalog.pg_depend d ON d.refclassid = t.classid AND d.refobjid = t.objid
            AND d.classid = 'pg_catalog.pg_class'::pg_catalog.regclass
        JOIN pg_catalog.pg_class c ON c.oid = d.objid
        JOIN pg_catalog.pg_namespace n ON n.oid = c.relnamespace
        WHERE (t.kind = 'std' AND c.relkind IN ('i', 'I', 'p')) OR (t.kind = 'parser' AND c.relkind = 'p')
        UNION
        SELECT DISTINCT pg_catalog.format('generated column %I.%I.%I', n.nspname, c.relname, a.attname)
        FROM target_objs t
        JOIN pg_catalog.pg_depend d ON d.refclassid = t.classid AND d.refobjid = t.objid
            AND d.classid = 'pg_catalog.pg_attrdef'::pg_catalog.regclass
        JOIN pg_catalog.pg_attrdef ad ON ad.oid = d.objid
        JOIN pg_catalog.pg_attribute a ON a.attrelid = ad.adrelid AND a.attnum = ad.adnum AND a.attgenerated <> ''
        JOIN pg_catalog.pg_class c ON c.oid = ad.adrelid
        JOIN pg_catalog.pg_namespace n ON n.oid = c.relnamespace
        WHERE t.kind = 'std'
    )
    SELECT pg_catalog.string_agg(description, ', ' ORDER BY description) INTO blocking_objects FROM blockers;

    IF blocking_objects IS NOT NULL THEN
        RAISE EXCEPTION 'cannot upgrade address_standardizer to STABLE while dependent objects exist: %. Drop, repartition, or recreate these objects before upgrading', blocking_objects;
    END IF;
END $preflight$;
