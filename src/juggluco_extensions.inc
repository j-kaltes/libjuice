/*
 * Juggluco-specific libjuice extensions.
 *
 * This file is included from src/juice.c after its normal includes.
 * It intentionally uses libjuice's internal agent/ICE definitions.
 */

#include <stdlib.h>

JUICE_EXPORT void resetAgent(juice_agent_t *agent) {
	if (!agent)
		return;

	/*
	 * A resolver thread can still be outstanding even before conn_impl exists.
	 * The upstream destroy path joins it before touching the connection state.
	 */
	if (agent->resolver_thread_started) {
		thread_join(agent->resolver_thread, NULL);
		agent->resolver_thread_started = false;
	}

	/*
	 * Stop/destroy the active connection implementation, but keep the
	 * juice_agent_t itself and its copied configuration.
	 */
	if (agent->conn_impl) {
		conn_destroy(agent);
		agent->conn_impl = NULL;
	}

	/*
	 * Current upstream STUN entries can own TURN state containing an allocated
	 * TURN map.  The old Juggluco range-memset reset would leak these objects.
	 */
	for (int i = 0; i < agent->entries_count; ++i) {
		agent_stun_entry_t *entry = agent->entries + i;
		if (entry->turn) {
			turn_destroy_map(&entry->turn->map);
			free(entry->turn);
			entry->turn = NULL;
		}
	}

	/*
	 * Preserve local.ice_ufrag and local.ice_pwd exactly as the old Juggluco
	 * resetAgent did.  Only the candidates/session flags are reset.
	 */
	memset(agent->local.candidates, 0, sizeof(agent->local.candidates));
	agent->local.ice_lite = false;
	agent->local.candidates_count = 0;
	agent->local.finished = false;

	memset(&agent->remote, 0, sizeof(agent->remote));
	memset(agent->candidate_pairs, 0, sizeof(agent->candidate_pairs));
	memset(agent->ordered_pairs, 0, sizeof(agent->ordered_pairs));
	memset(agent->entries, 0, sizeof(agent->entries));

	agent->selected_pair = NULL;
	agent->candidate_pairs_count = 0;
	agent->entries_count = 0;
	atomic_store(&agent->selected_entry, NULL);

	agent->pac_timestamp = 0;
	agent->nomination_timestamp = 0;
	agent->gathering_done = false;

	agent->registry = NULL;
	agent->conn_index = -1;
	agent->conn_impl = NULL;
	agent->resolver_thread_started = false;

	agent->state = JUICE_STATE_DISCONNECTED;
	agent->mode = AGENT_MODE_UNKNOWN;
}

static const char *juggluco_candidate_type_suffix(ice_candidate_type_t type) {
	switch (type) {
	case ICE_CANDIDATE_TYPE_HOST:
		return " Host";
	case ICE_CANDIDATE_TYPE_PEER_REFLEXIVE:
		return " Peer Reflexive";
	case ICE_CANDIDATE_TYPE_SERVER_REFLEXIVE:
		return " Server Reflexive";
	case ICE_CANDIDATE_TYPE_RELAYED:
		return " Relay";
	default:
		return " Unknown";
	}
}

static int juggluco_typed_address(
    const ice_candidate_t *candidate, char *buffer, size_t size) {
	if (!buffer)
		return size == 0 ? JUICE_ERR_SUCCESS : JUICE_ERR_INVALID;

	if (size == 0)
		return JUICE_ERR_SUCCESS;

	char address[JUICE_MAX_ADDRESS_STRING_LEN];
	if (addr_record_to_string(&candidate->resolved, address, sizeof(address)) < 0)
		return JUICE_ERR_FAILED;

	const int written =
	    snprintf(buffer, size, "%s%s", address,
	             juggluco_candidate_type_suffix(candidate->type));

	if (written < 0 || (size_t)written >= size)
		return JUICE_ERR_TOO_LARGE;

	return JUICE_ERR_SUCCESS;
}

JUICE_EXPORT int juice_get_selected_addresses_inc_type(
    juice_agent_t *agent,
    char *local, size_t local_size,
    char *remote, size_t remote_size) {
	if (!agent || (!local && local_size != 0) || (!remote && remote_size != 0))
		return JUICE_ERR_INVALID;

	ice_candidate_t local_candidate;
	ice_candidate_t remote_candidate;

	if (agent_get_selected_candidate_pair(
	        agent, &local_candidate, &remote_candidate) != 0)
		return JUICE_ERR_NOT_AVAIL;

	int ret = juggluco_typed_address(
	    &local_candidate, local, local_size);
	if (ret != JUICE_ERR_SUCCESS)
		return ret;

	return juggluco_typed_address(
	    &remote_candidate, remote, remote_size);
}
