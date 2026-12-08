// ============================================================================
// NBZ_ModdedPlayerBase.c - 4_World/modded
// RPC entry point. Server dispatches C2S admin/sync requests; client feeds the
// mirror. Every range check is done before touching the payload.
// ============================================================================

modded class PlayerBase
{
	override void OnRPC(PlayerIdentity sender, int rpc_type, ParamsReadContext ctx)
	{
		super.OnRPC(sender, rpc_type, ctx);

		if (rpc_type < NBZ_ERpc.S2C_SNAPSHOT_BEGIN)
			return;
		if (rpc_type > NBZ_ERpc.S2C_NOTIFY_DENIED)
			return;

		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			if (!manager)
				return;

			if (rpc_type == NBZ_ERpc.C2S_REQUEST_SYNC)
			{
				if (sender && manager.AllowSyncRequest(sender))
					manager.SendSnapshot(this, sender);
				return;
			}

			if (rpc_type == NBZ_ERpc.C2S_ADMIN_REQUEST)
			{
				manager.HandleAdminRPC(this, sender, ctx);
				return;
			}
			return;
		}

		NBZ_ClientCache.HandleClientRPC(rpc_type, ctx);
	}
}
