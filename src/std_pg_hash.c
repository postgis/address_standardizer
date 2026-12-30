

/* PostgreSQL headers */
#include "postgres.h"
#include "fmgr.h"
#include "miscadmin.h"
#include "utils/memutils.h"
#include "executor/spi.h"
#include "access/hash.h"
#include "utils/hsearch.h"
#include "funcapi.h"
#include "catalog/namespace.h"
#include "catalog/pg_type.h"
#include "utils/builtins.h"
#include "utils/inval.h"
#include "utils/lsyscache.h"
#include "utils/regproc.h"

/* standardizer headers */
#undef DEBUG
#include "pagc_api.h"
#include "pagc_std_api.h"
#include "std_pg_hash.h"

/* C headers */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <sys/time.h>
#include <string.h>
#include <stdio.h>

#ifdef DEBUG
#define SET_TIME(a) gettimeofday(&(a), NULL)

static double
elapsed_ms(struct timeval start, struct timeval end)
{ return (end.tv_sec - start.tv_sec) * 1000.0 + (end.tv_usec - start.tv_usec) / 1000.0; }
#else
#define SET_TIME(a) ((void)0)
#endif

#define MAX_RULE_LENGTH 128
#define TUPLIMIT 1000

#define STD_CACHE_ITEMS 4
#define STD_BACKEND_HASH_SIZE 16

typedef struct {
	MemoryContext context;
	STANDARDIZER *std;
} StdHashEntry;

static HTAB *StdHash = NULL;
static uint64 std_relcache_inval_gen = 0;
static bool std_relcache_cb_registered = false;

static void
StdRelcacheInvalCallback(Datum arg, Oid relid)
{
	(void)arg;
	(void)relid;
	std_relcache_inval_gen++;
}

typedef struct {
	char *lextab;
	char *gaztab;
	char *rultab;
	Oid lex_oid;
	Oid gaz_oid;
	Oid rul_oid;
	Oid role_oid;
	uint64 inval_gen;
	STANDARDIZER *std;
	MemoryContext std_mcxt;
} StdCacheItem;

typedef struct {
	StdCacheItem StdCache[STD_CACHE_ITEMS];
	int NextSlot;
	MemoryContext StdCacheContext;
} StdPortalCache;

typedef struct lex_columns {
	int seq;
	int word;
	int stdword;
	int token;
} lex_columns_t;

typedef struct rules_columns {
	int rule;
} rules_columns_t;

/* Memory context hash table function prototypes */
static void CreateStdHash(void);
static void AddStdHashEntry(MemoryContext mcxt, STANDARDIZER *std);
static StdHashEntry *GetStdHashEntry(MemoryContext mcxt);
static void DeleteStdHashEntry(MemoryContext mcxt);

static bool IsInStdPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab);
static STANDARDIZER *GetStdFromPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab);
static void AddToStdPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab);
static StdPortalCache *GetStdPortalCache(FunctionCallInfo fcinfo);

/* standardizer api functions */

static STANDARDIZER *CreateStd(char *lextab, char *gaztab, char *rultab);
static int parse_rule(char *buf, int *rule);
static int fetch_lex_columns(SPITupleTable *tuptable, lex_columns_t *lex_cols);
static int load_lex(LEXICON *lex, char *tabname);
static int fetch_rules_columns(SPITupleTable *tuptable, rules_columns_t *rules_cols);
static int load_rules(RULES *rules, char *tabname);

static void
StdCacheDelete(void *ptr)
{
	MemoryContext context = (MemoryContext)ptr;
	StdHashEntry *she;

	DBG("Enter: StdCacheDelete");
	/* lookup the hash entry in the global hash table
	   so we can free it */
	she = GetStdHashEntry(context);

	if (!she)
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR),
			 errmsg("missing address standardizer cache entry for context %p", (void *)context)));

	DBG("deleting std object (%p) with MemoryContext key (%p)", she->std, context);

	if (she->std)
		std_free(she->std);

	DeleteStdHashEntry(context);
}

static uint32
mcxt_ptr_hash_std(const void *key, Size keysize)
{
	Assert(keysize == sizeof(MemoryContext));
	return DatumGetUInt32(hash_any(key, (int)keysize));
}

static void
CreateStdHash(void)
{
	HASHCTL ctl;

	ctl.keysize = sizeof(MemoryContext);
	ctl.entrysize = sizeof(StdHashEntry);
	ctl.hash = mcxt_ptr_hash_std;

	StdHash = hash_create("PAGC Address Standardizer Backend MemoryContext Hash",
			      STD_BACKEND_HASH_SIZE,
			      &ctl,
			      (unsigned)HASH_ELEM | (unsigned)HASH_FUNCTION);
	DBG("CreateStdHash: created StdHash (%p)", StdHash);
}

static void
AddStdHashEntry(MemoryContext mcxt, STANDARDIZER *std)
{
	bool found;
	void **key;
	StdHashEntry *he;

	DBG("Enter: AddStdHashEntry(mcxt=%p, std=%p)", mcxt, std);
	/* The hash key is the MemoryContext pointer */
	key = (void *)&mcxt;

	he = (StdHashEntry *)hash_search(StdHash, key, HASH_ENTER, &found);
	DBG("AddStdHashEntry: he=%p, found=%d", he, found);
	if (!found)
	{
		DBG("&he->context=%p", &he->context);
		he->context = mcxt;
		DBG("&he->std=%p", &he->std);
		he->std = std;
		DBG("Leaving AddStdHashEntry");
	}
	else
	{
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR),
			 errmsg("address standardizer memory context %p is already in use", (void *)mcxt)));
	}
}

static StdHashEntry *
GetStdHashEntry(MemoryContext mcxt)
{
	void **key;
	StdHashEntry *he;

	DBG("Enter: GetStdHashEntry");
	key = (void *)&mcxt;
	he = (StdHashEntry *)hash_search(StdHash, key, HASH_FIND, NULL);
	return he;
}

static void
DeleteStdHashEntry(MemoryContext mcxt)
{
	void **key;
	StdHashEntry *he;

	DBG("Enter: DeleteStdHashEntry");
	key = (void *)&mcxt;
	he = (StdHashEntry *)hash_search(StdHash, key, HASH_REMOVE, NULL);
	if (!he)
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR),
			 errmsg("could not remove address standardizer entry for context %p", (void *)mcxt)));

	he->std = NULL;
}

/* public api */
bool
IsInStdCache(StdCache STDCache, char *lextab, char *gaztab, char *rultab)
{ return IsInStdPortalCache((StdPortalCache *)STDCache, lextab, gaztab, rultab); }

static Oid
resolve_tabname_oid(const char *tabname)
{
	List *names;
	RangeVar *rv;

	if (!tabname || !*tabname)
		return InvalidOid;

#if PG_VERSION_NUM < 160000
	names = stringToQualifiedNameList(tabname);
#else
	names = stringToQualifiedNameList(tabname, NULL);
#endif
	if (!names)
		return InvalidOid;

	rv = makeRangeVarFromNameList(names);
	return RangeVarGetRelid(rv, NoLock, true); /* missing_ok */
}

static bool
StdCacheItemMatches(const StdCacheItem *ci, Oid lex_oid, Oid gaz_oid, Oid rul_oid, Oid role_oid, uint64 inval_gen)
{
	return ci->std && OidIsValid(lex_oid) && OidIsValid(gaz_oid) && OidIsValid(rul_oid) && ci->lex_oid == lex_oid &&
	       ci->gaz_oid == gaz_oid && ci->rul_oid == rul_oid && ci->role_oid == role_oid &&
	       ci->inval_gen == inval_gen;
}

static bool
IsInStdPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab)
{
	int i;
	Oid lex_oid = resolve_tabname_oid(lextab);
	Oid gaz_oid = resolve_tabname_oid(gaztab);
	Oid rul_oid = resolve_tabname_oid(rultab);
	Oid role_oid = GetUserId();

	DBG("Enter: IsInStdPortalCache");
	for (i = 0; i < STD_CACHE_ITEMS; i++)
	{
		if (StdCacheItemMatches(
			&STDCache->StdCache[i], lex_oid, gaz_oid, rul_oid, role_oid, std_relcache_inval_gen))
			return TRUE;
	}

	return FALSE;
}

/* public api */
STANDARDIZER *
GetStdFromStdCache(StdCache STDCache, char *lextab, char *gaztab, char *rultab)
{ return GetStdFromPortalCache((StdPortalCache *)STDCache, lextab, gaztab, rultab); }

static STANDARDIZER *
GetStdFromPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab)
{
	int i;
	Oid lex_oid = resolve_tabname_oid(lextab);
	Oid gaz_oid = resolve_tabname_oid(gaztab);
	Oid rul_oid = resolve_tabname_oid(rultab);
	Oid role_oid = GetUserId();

	DBG("Enter: GetStdFromPortalCache");
	for (i = 0; i < STD_CACHE_ITEMS; i++)
	{
		if (StdCacheItemMatches(
			&STDCache->StdCache[i], lex_oid, gaz_oid, rul_oid, role_oid, std_relcache_inval_gen))
			return STDCache->StdCache[i].std;
	}

	return NULL;
}

static void
DeleteNextSlotFromStdCache(StdPortalCache *STDCache)
{
	MemoryContext old_context;

	DBG("Enter: DeleteNextSlotFromStdCache");
	if (STDCache->StdCache[STDCache->NextSlot].std != NULL)
	{
		StdCacheItem *ce = &STDCache->StdCache[STDCache->NextSlot];
		DBG("Removing STD cache entry ('%s', '%s', '%s') index %d",
		    ce->lextab,
		    ce->gaztab,
		    ce->rultab,
		    STDCache->NextSlot);

		/* zero out the entries and free the memory context
		   We will get a callback to free the std object.
		*/
		old_context = MemoryContextSwitchTo(STDCache->StdCacheContext);
		MemoryContextDelete(ce->std_mcxt);
		pfree(ce->lextab);
		ce->lextab = NULL;
		pfree(ce->gaztab);
		ce->gaztab = NULL;
		pfree(ce->rultab);
		ce->rultab = NULL;
		ce->lex_oid = InvalidOid;
		ce->gaz_oid = InvalidOid;
		ce->rul_oid = InvalidOid;
		ce->role_oid = InvalidOid;
		ce->inval_gen = 0;
		ce->std = NULL;
		MemoryContextSwitchTo(old_context);
	}
}

/* public api */
void
AddToStdCache(StdCache cache, char *lextab, char *gaztab, char *rultab)
{ AddToStdPortalCache((StdPortalCache *)cache, lextab, gaztab, rultab); }

static void
AddToStdPortalCache(StdPortalCache *STDCache, char *lextab, char *gaztab, char *rultab)
{
	MemoryContext STDMemoryContext;
	MemoryContext old_context;
	STANDARDIZER *std = NULL;
	MemoryContextCallback *callback;

	DBG("Enter: AddToStdPortalCache");
	std = CreateStd(lextab, gaztab, rultab);
	if (!std)
		ereport(
		    ERROR,
		    (errcode(ERRCODE_INTERNAL_ERROR),
		     errmsg(
			 "could not create address standardizer for \"%s\", \"%s\", \"%s\"", lextab, gaztab, rultab)));

	/* if the NextSlot in the cache is used, then delete it */
	if (STDCache->StdCache[STDCache->NextSlot].std != NULL)
	{
#ifdef DEBUG
		StdCacheItem *ce = &STDCache->StdCache[STDCache->NextSlot];
		DBG("Removing item from STD cache ('%s', '%s', '%s') index %d",
		    ce->lextab,
		    ce->gaztab,
		    ce->rultab,
		    STDCache->NextSlot);
#endif
		DeleteNextSlotFromStdCache(STDCache);
	}

	DBG("Adding item to STD cache ('%s', '%s', '%s') index %d", lextab, gaztab, rultab, STDCache->NextSlot);

	STDMemoryContext = AllocSetContextCreate(STDCache->StdCacheContext,
						 "PAGC STD Memory Context",
						 ALLOCSET_SMALL_MINSIZE,
						 (Size)ALLOCSET_SMALL_INITSIZE,
						 (Size)ALLOCSET_SMALL_MAXSIZE);

	/* Allocate the reset callback in the context it manages so it is freed with it. */
	callback = MemoryContextAlloc(STDMemoryContext, sizeof(MemoryContextCallback));
	callback->arg = STDMemoryContext;
	callback->func = StdCacheDelete;
	MemoryContextRegisterResetCallback(STDMemoryContext, callback);

	/* Create the backend hash if it doesn't already exist */
	DBG("Check if StdHash exists (%p)", StdHash);
	if (!StdHash)
		CreateStdHash();

	/*
	 * Add the MemoryContext to the backend hash so we can
	 * clean up upon portal shutdown
	 */
	DBG("Adding standardizer obj (%p) to hash table with MemoryContext key (%p)", std, STDMemoryContext);

	AddStdHashEntry(STDMemoryContext, std);

	/* change memory contexts so the pstrdup are allocated in the
	 * context of this cache item. They will be freed when the
	 * cache item is deleted.
	 */
	DBG("AddToStdPortalCache: changing memory context to %p", STDCache->StdCacheContext);
	old_context = MemoryContextSwitchTo(STDCache->StdCacheContext);
	DBG("  old_context= %p", old_context);
	STDCache->StdCache[STDCache->NextSlot].lextab = pstrdup(lextab);
	DBG("  pstrdup(lextab) completed");
	STDCache->StdCache[STDCache->NextSlot].gaztab = pstrdup(gaztab);
	DBG("  pstrdup(gaztab) completed");
	STDCache->StdCache[STDCache->NextSlot].rultab = pstrdup(rultab);
	DBG("  pstrdup(rultab) completed");
	MemoryContextSwitchTo(old_context);
	DBG(" changed memory context to %p", old_context);

	STDCache->StdCache[STDCache->NextSlot].lex_oid = resolve_tabname_oid(lextab);
	STDCache->StdCache[STDCache->NextSlot].gaz_oid = resolve_tabname_oid(gaztab);
	STDCache->StdCache[STDCache->NextSlot].rul_oid = resolve_tabname_oid(rultab);
	STDCache->StdCache[STDCache->NextSlot].role_oid = GetUserId();
	STDCache->StdCache[STDCache->NextSlot].inval_gen = std_relcache_inval_gen;
	STDCache->StdCache[STDCache->NextSlot].std = std;
	STDCache->StdCache[STDCache->NextSlot].std_mcxt = STDMemoryContext;
	STDCache->NextSlot = (STDCache->NextSlot + 1) % STD_CACHE_ITEMS;
	DBG("STDCache->NextSlot=%d", STDCache->NextSlot);
}

/* public api */
StdCache
GetStdCache(FunctionCallInfo fcinfo)
{ return (StdCache)GetStdPortalCache(fcinfo); }

static StdPortalCache *
GetStdPortalCache(FunctionCallInfo fcinfo)
{
	StdPortalCache *STDCache;

	DBG("Enter: GetStdPortalCache");
	if (!std_relcache_cb_registered)
	{
		CacheRegisterRelcacheCallback(StdRelcacheInvalCallback, (Datum)0);
		std_relcache_cb_registered = true;
	}
	/* create it if we don't already have one for this portal */
	if (fcinfo->flinfo->fn_extra == NULL)
	{
		MemoryContext old_context;

		old_context = MemoryContextSwitchTo(fcinfo->flinfo->fn_mcxt);
		STDCache = palloc(sizeof(StdPortalCache));
		MemoryContextSwitchTo(old_context);

		if (STDCache)
		{
			int i;

			DBG("Allocating STDCache for portal with STD MemoryContext (%p)", fcinfo->flinfo->fn_mcxt);
			/* Initialize cache entries. */
			for (i = 0; i < STD_CACHE_ITEMS; i++)
			{
				STDCache->StdCache[i].lextab = NULL;
				STDCache->StdCache[i].gaztab = NULL;
				STDCache->StdCache[i].rultab = NULL;
				STDCache->StdCache[i].lex_oid = InvalidOid;
				STDCache->StdCache[i].gaz_oid = InvalidOid;
				STDCache->StdCache[i].rul_oid = InvalidOid;
				STDCache->StdCache[i].role_oid = InvalidOid;
				STDCache->StdCache[i].inval_gen = 0;
				STDCache->StdCache[i].std = NULL;
				STDCache->StdCache[i].std_mcxt = NULL;
			}
			STDCache->NextSlot = 0;
			STDCache->StdCacheContext = fcinfo->flinfo->fn_mcxt;

			/* Store the pointer in fcinfo->flinfo->fn_extra */
			fcinfo->flinfo->fn_extra = STDCache;
		}
	}
	else
	{
		/* Use the existing cache */
		STDCache = fcinfo->flinfo->fn_extra;
	}

	return STDCache;
}

/* public api */
STANDARDIZER *
GetStdUsingFCInfo(FunctionCallInfo fcinfo, char *lextab, char *gaztab, char *rultab)
{
	STANDARDIZER *std;
	StdCache *std_cache = NULL;

	DBG("GetStdUsingFCInfo: calling GetStdCache(fcinfo)");
	std_cache = GetStdCache(fcinfo);
	if (!std_cache)
		return NULL;

	DBG("GetStdUsingFCInfo: calling IsInStdCache(std_cache, lextab, gaztab, rultab)");
	if (!IsInStdCache(std_cache, lextab, gaztab, rultab))
	{
		DBG("GetStdUsingFCInfo: calling AddToStdCache(std_cache, lextab, gaztab, rultab)");
		AddToStdCache(std_cache, lextab, gaztab, rultab);
	}

	DBG("GetStdUsingFCInfo: GetStdFromStdCache(std_cache, lextab, gaztab, rultab)");
	std = GetStdFromStdCache(std_cache, lextab, gaztab, rultab);

	return std;
}

typedef struct {
	MemoryContextCallback cb;
	STANDARDIZER *std;
	LEXICON *lex;
	LEXICON *gaz;
	RULES *rules;
} CreateStdCleanup;

static void
create_std_cleanup_cb(void *arg)
{
	CreateStdCleanup *cleanup = (CreateStdCleanup *)arg;

	if (cleanup->rules)
	{
		rules_free(cleanup->rules);
		cleanup->rules = NULL;
	}
	if (cleanup->gaz)
	{
		lex_free(cleanup->gaz);
		cleanup->gaz = NULL;
	}
	if (cleanup->lex)
	{
		lex_free(cleanup->lex);
		cleanup->lex = NULL;
	}
	if (cleanup->std)
	{
		std_free(cleanup->std);
		cleanup->std = NULL;
	}
}

static STANDARDIZER *
CreateStd(char *lextab, char *gaztab, char *rultab)
{
	CreateStdCleanup *cleanup;
	STANDARDIZER *result;
	LEXICON *lex_owned;
	LEXICON *gaz_owned;
	int err;
	int SPIcode;

	DBG("Enter: CreateStd");

	/* Free partially constructed PAGC objects via a reset callback rather
	 * than PG_TRY so MinGW builds running under MSVC PostgreSQL do not
	 * longjmp through a module-local catch frame. */
	cleanup = (CreateStdCleanup *)palloc0(sizeof(*cleanup));
	cleanup->cb.func = create_std_cleanup_cb;
	cleanup->cb.arg = cleanup;
	MemoryContextRegisterResetCallback(CurrentMemoryContext, &cleanup->cb);

	SPIcode = SPI_connect();
	if (SPIcode != SPI_OK_CONNECT)
		ereport(ERROR, (errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not connect to SPI manager")));

	cleanup->std = std_init();
	if (!cleanup->std)
		ereport(ERROR, (errcode(ERRCODE_OUT_OF_MEMORY), errmsg("out of memory")));

	cleanup->lex = lex_init(cleanup->std->err_p);
	if (!cleanup->lex)
		ereport(ERROR, (errcode(ERRCODE_OUT_OF_MEMORY), errmsg("out of memory")));

	err = load_lex(cleanup->lex, lextab);
	if (err == -1)
		ereport(ERROR,
			(errcode(ERRCODE_DATA_EXCEPTION), errmsg("could not load lexicon table \"%s\"", lextab)));

	cleanup->gaz = lex_init(cleanup->std->err_p);
	if (!cleanup->gaz)
		ereport(ERROR, (errcode(ERRCODE_OUT_OF_MEMORY), errmsg("out of memory")));

	err = load_lex(cleanup->gaz, gaztab);
	if (err == -1)
		ereport(ERROR,
			(errcode(ERRCODE_DATA_EXCEPTION), errmsg("could not load gazetteer table \"%s\"", gaztab)));

	cleanup->rules = rules_init(cleanup->std->err_p);
	if (!cleanup->rules)
		ereport(ERROR, (errcode(ERRCODE_OUT_OF_MEMORY), errmsg("out of memory")));

	err = load_rules(cleanup->rules, rultab);
	if (err == -1)
		ereport(ERROR, (errcode(ERRCODE_DATA_EXCEPTION), errmsg("could not load rules table \"%s\"", rultab)));

	/* std_use_lex and std_use_gaz always consume and free their argument. */
	lex_owned = cleanup->lex;
	cleanup->lex = NULL;
	if (!std_use_lex(cleanup->std, lex_owned))
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not install lexicon table \"%s\"", lextab)));

	gaz_owned = cleanup->gaz;
	cleanup->gaz = NULL;
	if (std_use_gaz(cleanup->std, gaz_owned) != 0)
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not install gazetteer table \"%s\"", gaztab)));

	if (std_use_rules(cleanup->std, cleanup->rules) != 0)
		ereport(ERROR,
			(errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not install rules table \"%s\"", rultab)));
	cleanup->rules = NULL;

	if (std_ready_standardizer(cleanup->std) != 0)
		ereport(ERROR, (errcode(ERRCODE_INTERNAL_ERROR), errmsg("could not initialize address standardizer")));

	SPI_finish();
	result = cleanup->std;
	cleanup->std = NULL;
	return result;
}

static int
parse_rule(char *buf, int *rule)
{
	int nr = 0;

	for (;;)
	{
		char *end;
		long value;

		while (isspace((unsigned char)*buf))
			buf++;
		if (*buf == '\0')
			return nr;

		errno = 0;
		value = strtol(buf, &end, 10);
		if (end == buf || errno == ERANGE || value < INT_MIN || value > INT_MAX)
			return -2;
		if (*end != '\0' && !isspace((unsigned char)*end))
			return -2;
		if (nr >= MAX_RULE_LENGTH)
			return -1;
		rule[nr++] = (int)value;
		buf = end;
		if (nr == 1 && rule[0] == FAIL)
		{
			while (isspace((unsigned char)*buf))
				buf++;
			return *buf == '\0' ? nr : -2;
		}
	}
}

typedef struct {
	const char *name;
	Oid type;
	int *attnum;
} spi_column_desc;

static int
fetch_spi_columns(TupleDesc tupdesc,
		  const spi_column_desc *columns,
		  int count,
		  const char *missing_notice,
		  const char *type_notice)
{
	int i;
	bool missing = false;
	bool wrong_type = false;

	/* Check for missing columns before reporting type errors. */
	for (i = 0; i < count; i++)
	{
		*columns[i].attnum = SPI_fnumber(tupdesc, columns[i].name);
		if (*columns[i].attnum == SPI_ERROR_NOATTRIBUTE)
			missing = true;
	}
	if (missing)
	{
		ereport(NOTICE, (errmsg("%s", missing_notice)));
		return -1;
	}

	for (i = 0; i < count; i++)
	{
		Oid actual = SPI_gettypeid(tupdesc, *columns[i].attnum);
		if (actual != columns[i].type)
		{
			DBG("check_spi_col_type: expecting %d, got: %d", columns[i].type, actual);
			wrong_type = true;
		}
	}
	if (wrong_type)
	{
		ereport(NOTICE, (errmsg("%s", type_notice)));
		return -1;
	}
	return 0;
}

static bool
get_tuple_int32(HeapTuple tuple, TupleDesc tupdesc, int attnum, const char *null_msg, int *out)
{
	bool isnull;
	Datum value = SPI_getbinval(tuple, tupdesc, attnum, &isnull);

	if (isnull)
	{
		ereport(NOTICE, (errmsg("%s", null_msg)));
		return false;
	}
	*out = DatumGetInt32(value);
	return true;
}

static int
fetch_lex_columns(SPITupleTable *tuptable, lex_columns_t *lex_cols)
{
	const spi_column_desc columns[] = {{"seq", INT4OID, &lex_cols->seq},
					   {"word", TEXTOID, &lex_cols->word},
					   {"stdword", TEXTOID, &lex_cols->stdword},
					   {"token", INT4OID, &lex_cols->token}};

	return fetch_spi_columns(
	    tuptable->tupdesc,
	    columns,
	    lengthof(columns),
	    "lexicon queries must return columns 'seq', 'word', 'stdword' and 'token'",
	    "lexicon column types must be: 'seq' int4, 'word' text, 'stdword' text, and 'token' int4");
}

/*
 * Resolve a user-supplied table name through PostgreSQL's catalog (respecting
 * search_path, quoting rules, etc.) and return a schema-qualified, properly
 * quoted identifier safe for embedding in SQL strings.  Returns NULL if the
 * relation does not exist or the name cannot be parsed.
 */
char *
resolve_and_quote_tabname(const char *tabname)
{
	Oid relid;
	char *relname;
	char *nspname;

	relid = resolve_tabname_oid(tabname);
	if (!OidIsValid(relid))
		return NULL;

	relname = get_rel_name(relid);
	nspname = get_namespace_name(get_rel_namespace(relid));

	if (!relname || !nspname)
		return NULL;

	return psprintf("%s.%s", quote_identifier(nspname), quote_identifier(relname));
}

static int
load_lex(LEXICON *lex, char *tab)
{
	SPIPlanPtr SPIplan;
	Portal SPIportal;
	bool moredata = TRUE;
#ifdef DEBUG
	struct timeval t1, t2;
#endif
	char *sql;

	uint64 ntuples;
#ifdef DEBUG
	uint64 total_tuples = 0;
#endif

	lex_columns_t lex_columns = {.seq = -1, .word = -1, .stdword = -1, .token = -1};

	int seq;
	char *word;
	char *stdword;
	int token;

	DBG("start load_lex\n");
	SET_TIME(t1);

	if (!tab || !strlen(tab))
	{
		ereport(NOTICE, (errmsg("lexicon table name is empty")));
		return -1;
	}
	{
		char *safe_tab = resolve_and_quote_tabname(tab);
		if (!safe_tab)
		{
			ereport(NOTICE, (errmsg("lexicon table \"%s\" does not exist", tab)));
			return -1;
		}
		/* Load order sets definition priority, and IDs vary across installs. */
		sql = psprintf(
		    "select seq, word, stdword, token from %s "
		    "order by word, seq, token, stdword",
		    safe_tab);
	}

	SPIplan = SPI_prepare(sql, 0, NULL);
	if (!SPIplan)
	{
		ereport(NOTICE, (errmsg("could not prepare lexicon query: %s", sql)));
		return -1;
	}

	SPIportal = SPI_cursor_open(NULL, SPIplan, NULL, NULL, true);
	if (!SPIportal)
	{
		ereport(NOTICE, (errmsg("could not open lexicon cursor: %s", sql)));
		return -1;
	}

	{
		int status = 0;

		while (moredata == TRUE && status == 0)
		{
			SPITupleTable *tuptable;

			SPI_cursor_fetch(SPIportal, TRUE, TUPLIMIT);
			tuptable = SPI_tuptable;
			if (!tuptable)
			{
				ereport(NOTICE, (errmsg("lexicon cursor returned no tuple table")));
				status = -1;
				break;
			}

			if (lex_columns.seq == -1)
				status = fetch_lex_columns(tuptable, &lex_columns);

			ntuples = SPI_processed;
#ifdef DEBUG
			total_tuples += ntuples;
#endif

			if (status == 0 && ntuples > 0)
			{
				uint64 t;
				TupleDesc tupdesc = tuptable->tupdesc;

				for (t = 0; t < ntuples; t++)
				{
					HeapTuple tuple = tuptable->vals[t];

					if (!get_tuple_int32(tuple,
							     tupdesc,
							     lex_columns.seq,
							     "lexicon table contains a NULL seq value",
							     &seq))
					{
						status = -1;
						break;
					}
					word = SPI_getvalue(tuple, tupdesc, lex_columns.word);
					stdword = SPI_getvalue(tuple, tupdesc, lex_columns.stdword);
					if (!word || !stdword)
					{
						ereport(NOTICE,
							(errmsg("lexicon table \"%s\" contains a NULL word or stdword",
								tab)));
						status = -1;
						break;
					}
					if (!get_tuple_int32(tuple,
							     tupdesc,
							     lex_columns.token,
							     "lexicon table contains a NULL token value",
							     &token))
					{
						status = -1;
						break;
					}
					if (lex_add_entry(lex, seq, word, stdword, token) == ERR_FAIL)
					{
						ereport(NOTICE, (errmsg("could not add lexicon entry \"%s\"", word)));
						status = -1;
						break;
					}
				}
			}
			else if (status == 0)
			{
				moredata = FALSE;
			}

			SPI_freetuptable(tuptable);
		}

		SPI_cursor_close(SPIportal);
		if (status != 0)
			return status;
	}

	SET_TIME(t2);
	DBG("Time to read " UINT64_FORMAT " lexicon records: %.1f ms.", total_tuples, elapsed_ms(t1, t2));

	return 0;
}

static int
fetch_rules_columns(SPITupleTable *tuptable, rules_columns_t *rules_cols)
{
	const spi_column_desc columns[] = {{"rule", TEXTOID, &rules_cols->rule}};

	return fetch_spi_columns(tuptable->tupdesc,
				 columns,
				 lengthof(columns),
				 "rules queries must return column 'rule'",
				 "rules column type must be: 'rule' text");
}

static int64
parse_rule_id(const char *id_str)
{
	char *end;
	long long val;

	if (!id_str)
		return -1;

	while (isspace((unsigned char)*id_str))
		id_str++;
	if (*id_str == '\0')
		return -1;

	errno = 0;
	val = strtoll(id_str, &end, 10);
	if (errno == ERANGE || end == id_str)
		return -1;
	if (*end == '.')
	{
		end++;
		if (*end != '0')
			return -1;
		while (*end == '0')
			end++;
	}
	while (isspace((unsigned char)*end))
		end++;
	if (*end != '\0')
		return -1;

	return (int64)val;
}

static int
load_rules(RULES *rules, char *tab)
{
	int ret;
	SPIPlanPtr SPIplan;
	Portal SPIportal;
	bool moredata = TRUE;
#ifdef DEBUG
	struct timeval t1, t2;
#endif
	char *sql;

	int rule_arr[MAX_RULE_LENGTH];

	uint64 ntuples;
	uint64 total_tuples = 0;

	rules_columns_t rules_columns = {.rule = -1};

	char *rule;

	DBG("start load_rules\n");
	SET_TIME(t1);

	if (!tab || !strlen(tab))
	{
		ereport(NOTICE, (errmsg("rules table name is empty")));
		return -1;
	}
	{
		char *safe_tab = resolve_and_quote_tabname(tab);
		if (!safe_tab)
		{
			ereport(NOTICE, (errmsg("rules table \"%s\" does not exist", tab)));
			return -1;
		}
		sql = psprintf("SELECT r.id::text AS rule_id, r.rule FROM %s AS r ORDER BY r.id", safe_tab);
	}

	/* Prepare the query for the rules table. */
	SPIplan = SPI_prepare(sql, 0, NULL);
	if (!SPIplan)
	{
		ereport(NOTICE, (errmsg("could not prepare rules query: %s", sql)));
		return -1;
	}

	SPIportal = SPI_cursor_open(NULL, SPIplan, NULL, NULL, true);
	if (!SPIportal)
	{
		ereport(NOTICE, (errmsg("could not open rules cursor: %s", sql)));
		return -1;
	}

	{
		int status = 0;

		while (moredata == TRUE && status == 0)
		{
			SPITupleTable *tuptable;

			SPI_cursor_fetch(SPIportal, TRUE, TUPLIMIT);
			tuptable = SPI_tuptable;
			if (!tuptable)
			{
				ereport(NOTICE, (errmsg("rules cursor returned no tuple table")));
				status = -1;
				break;
			}

			if (rules_columns.rule == -1)
				status = fetch_rules_columns(tuptable, &rules_columns);

			ntuples = SPI_processed;

			if (status == 0 && ntuples > 0)
			{
				uint64 t;
				TupleDesc tupdesc = tuptable->tupdesc;

				for (t = 0; t < ntuples; t++)
				{
					int nr;
					int prev_count;
					char *id_str;
					int64 rule_id;
					HeapTuple tuple = tuptable->vals[t];

					id_str = SPI_getvalue(tuple, tupdesc, 1);
					rule_id = parse_rule_id(id_str);
					if (id_str)
						pfree(id_str);
					rule = SPI_getvalue(tuple, tupdesc, rules_columns.rule);
					if (!rule)
					{
						ereport(NOTICE,
							(errmsg("rules table \"%s\" contains a NULL rule", tab)));
						status = -1;
						break;
					}
					nr = parse_rule(rule, rule_arr);
					if (nr == -1)
					{
						ereport(NOTICE, (errmsg("rule exceeds %d terms", MAX_RULE_LENGTH)));
						status = -1;
						break;
					}
					if (nr == -2)
					{
						ereport(NOTICE,
							(errmsg("invalid integer token in rule " UINT64_FORMAT ": %s",
								total_tuples + t + 1,
								rule)));
						status = -1;
						break;
					}
					prev_count = rules->rule_number;
					ret = rules_add_rule(rules, nr, rule_arr);
					if (ret != 0)
					{
						ereport(NOTICE,
							(errmsg("invalid rule " UINT64_FORMAT " (error %d): %s",
								total_tuples + t + 1,
								ret,
								rule)));
						status = -1;
						break;
					}
					if (rules->rule_number > prev_count)
						rules_set_last_rule_id(rules, rule_id);
				}
			}
			else if (status == 0)
			{
				moredata = FALSE;
			}

			SPI_freetuptable(tuptable);
			total_tuples += ntuples;
		}

		SPI_cursor_close(SPIportal);
		if (status != 0)
			return status;
	}

	ret = rules_ready(rules);
	if (ret != 0)
	{
		ereport(NOTICE, (errmsg("could not finalize rules table (error %d)", ret)));
		return -1;
	}

	SET_TIME(t2);
	DBG("Time to read " UINT64_FORMAT " rule records: %.1f ms.", total_tuples, elapsed_ms(t1, t2));

	return 0;
}
