/* User applications acquire boot-lifetime trust when XNU loads their signature.
 * Call only with the CDHash/hash type from cs_blob_init_validated, never user data.
 * The original AMFI and VM page-hash checks still run after this registration. */
static bool
appsync_user_code_path(const char *path)
{
	if (path == NULL) {
		return false;
	}
	const char *part;
	if (strncmp(path, "/private/var/", 13) == 0) {
		part = path + 13;
	} else if (strncmp(path, "/var/", 5) == 0) {
		part = path + 5;
	} else {
		return false;
	}
	if (strnstr(part, "/../", strlen(part)) || strnstr(part, "/./", strlen(part))) {
		return false;
	}
	const char *end;
	while ((end = strchr(part, '/')) != NULL) {
		if (end - part > 4 && memcmp(end - 4, ".app", 4) == 0 && end[1]) {
			return true;
		}
		part = end + 1;
	}
	return false;
}

bool
appsync_is_user_code(const char *path)
{
	uint32_t enabled = 0;
	PE_parse_boot_argn("appsync", &enabled, sizeof(enabled));
	return enabled == 1 && appsync_user_code_path(path);
}

volatile uint32_t appsync_trust_stats[4];

kern_return_t
appsync_trust_user_code(const char *path, const uint8_t cdhash[20], uint8_t hash_type)
{
	uint32_t enabled = 0;
	PE_parse_boot_argn("appsync", &enabled, sizeof(enabled));
	if (enabled != 1 || !appsync_user_code_path(path)) {
		return KERN_SUCCESS;
	}
#if CONFIG_SPTM || PMAP_CS_PPL_MONITOR
	return KERN_NOT_SUPPORTED;
#else
	if (!cdhash || hash_type < 1 || hash_type > 4 || !amfi || !trust_cache_rt) {
		return KERN_INVALID_ARGUMENT;
	}
	TrustCacheQueryToken_t token = {0};
	if (xnu_query_trust_cache(kTCQueryTypeAll, cdhash, &token) == KERN_SUCCESS) {
		return KERN_SUCCESS;
	}
	const size_t size = sizeof(TrustCacheModule2_t) + sizeof(TrustCacheEntry2_t);
	TrustCache_t *cache = kalloc_type(TrustCache_t, Z_WAITOK_ZERO);
	uint8_t *bytes = kalloc_data(size, Z_WAITOK_ZERO);
	if (!cache || !bytes) {
		if (bytes) kfree_data(bytes, size);
		if (cache) kfree_type(TrustCache_t, cache);
		return KERN_RESOURCE_SHORTAGE;
	}
	TrustCacheModule2_t *module = (TrustCacheModule2_t *)bytes;
	module->version = 2;
	memcpy(module->uuid, cdhash, sizeof(module->uuid));
	module->uuid[0] ^= 0xa5;
	module->uuid[15] ^= hash_type;
	module->numEntries = 1;
	memcpy(module->entries[0].CDHash, cdhash, 20);
	module->entries[0].hashType = hash_type;

	static uint32_t user_modules;
	bool inserted = false;
	kern_return_t result = KERN_FAILURE;
	lck_rw_lock_exclusive(&trust_cache_rt_lock);
	TCReturn_t status = amfi->TrustCache.query(trust_cache_rt, kTCQueryTypeAll, cdhash, &token);
	if (status.error == kTCReturnSuccess) {
		result = KERN_SUCCESS;
	} else if (status.error == kTCReturnNotFound && user_modules < 65536) {
		status = amfi->TrustCache.loadModule(trust_cache_rt, kTCTypeEngineering,
		    cache, (uintptr_t)bytes, size);
		if (status.error == kTCReturnSuccess) {
			++user_modules;
			inserted = true;
			result = KERN_SUCCESS;
		}
	} else if (user_modules >= 65536) {
		result = KERN_RESOURCE_SHORTAGE;
	}
	lck_rw_unlock_exclusive(&trust_cache_rt_lock);
	if (!inserted) {
		kfree_data(bytes, size);
		kfree_type(TrustCache_t, cache);
	} else {
		__atomic_fetch_add(&appsync_trust_stats[0], 1u, __ATOMIC_RELAXED);
		printf("[appsync-trust] loaded user code %s\n", path);
	}
	if (result != KERN_SUCCESS) {
		__atomic_fetch_add(&appsync_trust_stats[1], 1u, __ATOMIC_RELAXED);
		__atomic_store_n(&appsync_trust_stats[2], (uint32_t)result, __ATOMIC_RELAXED);
		__atomic_store_n(&appsync_trust_stats[3],
		    ((uint32_t)status.component << 16) | ((uint32_t)status.error << 8) | status.uniqueError,
		    __ATOMIC_RELAXED);
		printf("[appsync-trust] registration failed %d (tc=%u/%u/%u) for %s\n",
		    result, status.component, status.error, status.uniqueError, path);
	}
	return result;
#endif
}
