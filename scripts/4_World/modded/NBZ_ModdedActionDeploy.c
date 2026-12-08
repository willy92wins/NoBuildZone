// ============================================================================
// NBZ_ModdedActionDeploy.c - 4_World/modded
// H3/H4/H5/H6: deploy and place gates. The server checks the exact position
// vanilla will use; the client only hides the action and tints the hologram.
// ============================================================================

class NBZ_DeployGate
{
	static bool HasPosition(vector pos)
	{
		if (pos[0] != 0.0)
			return true;
		if (pos[1] != 0.0)
			return true;
		if (pos[2] != 0.0)
			return true;
		return false;
	}

	static bool CornersEnabled()
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			return manager && manager.GetFootprintCorners();
		}
		return NBZ_ClientCache.GetFootprintCorners();
	}

	static bool CornersDenied(Object subject, Hologram holo)
	{
		if (!subject || !holo)
			return false;
		EntityAI projection = holo.GetProjectionEntity();
		if (!projection)
			return false;

		vector leftClose = projection.CoordToParent(holo.GetLeftCloseProjectionVector());
		vector rightClose = projection.CoordToParent(holo.GetRightCloseProjectionVector());
		vector leftFar = projection.CoordToParent(holo.GetLeftFarProjectionVector());
		vector rightFar = projection.CoordToParent(holo.GetRightFarProjectionVector());

		if (NBZ_Gate.Deny(subject, leftClose))
			return true;
		if (NBZ_Gate.Deny(subject, rightClose))
			return true;
		if (NBZ_Gate.Deny(subject, leftFar))
			return true;
		if (NBZ_Gate.Deny(subject, rightFar))
			return true;
		return false;
	}

	static bool DeniedFor(ItemBase item, Hologram holo, vector pos, bool checkCorners)
	{
		// The decision follows the object that would be created. Tents and
		// base-building kits keep/are their item; other deployables use the
		// projection entity. The held tool (e.g. a Shovel for a GardenPlot)
		// must not veto an allowed projection.
		Object subject = NBZ_Gate.SubjectForDeploy(item, holo);

		if (subject && NBZ_Gate.Deny(subject, pos))
			return true;

		if (checkCorners && CornersEnabled() && CornersDenied(subject, holo))
			return true;

		return false;
	}

	static Object SubjectFor(ItemBase item, Hologram holo)
	{
		return NBZ_Gate.SubjectForDeploy(item, holo);
	}
}

modded class ActionDeployBase
{
	override void OnFinishProgressServer(ActionData action_data)
	{
		PlaceObjectActionData placement = PlaceObjectActionData.Cast(action_data);
		if (placement && placement.m_MainItem && placement.m_Player)
		{
			PlayerBase player = PlayerBase.Cast(placement.m_Player);
			Hologram holoServer = null;
			if (player)
				holoServer = player.GetHologramServer();

			bool usesHologram = ActionUsesHologram();
			vector pos = placement.m_Position;
			if (!usesHologram)
				pos = placement.m_Player.GetPosition() + (placement.m_Player.GetDirection() * POSITION_OFFSET);
			else if (!NBZ_DeployGate.HasPosition(pos) && holoServer)
				pos = holoServer.GetProjectionPosition();

			if (NBZ_DeployGate.DeniedFor(placement.m_MainItem, holoServer, pos, usesHologram))
			{
				NBZ_Gate.LogDeny("deploy-finish", NBZ_DeployGate.SubjectFor(placement.m_MainItem, holoServer), pos, player);
				NBZ_Gate.Notify(player);
				return;
			}
		}

		super.OnFinishProgressServer(action_data);
	}
}

modded class ActionDeployObject
{
	override bool ActionCondition(PlayerBase player, ActionTarget target, ItemBase item)
	{
		if (!g_Game.IsDedicatedServer() && player && player.IsPlacingLocal() && item)
		{
			Hologram holoLocal = player.GetHologramLocal();
			if (holoLocal && holoLocal.NBZ_IsBlockedByZone())
				return false;
		}
		return super.ActionCondition(player, target, item);
	}

	override bool ActionConditionContinue(ActionData action_data)
	{
		if (g_Game.IsDedicatedServer())
		{
			PlaceObjectActionData placement = PlaceObjectActionData.Cast(action_data);
			if (placement && placement.m_MainItem && placement.m_Player)
			{
				PlayerBase player = PlayerBase.Cast(placement.m_Player);
				Hologram holoServer = null;
				if (player)
					holoServer = player.GetHologramServer();

				bool usesHologram = ActionUsesHologram();
				vector pos = placement.m_Position;
				if (!usesHologram)
					pos = placement.m_Player.GetPosition() + (placement.m_Player.GetDirection() * POSITION_OFFSET);
				else if (!NBZ_DeployGate.HasPosition(pos) && holoServer)
					pos = holoServer.GetProjectionPosition();

				if (NBZ_DeployGate.DeniedFor(placement.m_MainItem, holoServer, pos, usesHologram))
				{
					NBZ_Gate.LogDeny("deploy-continue", NBZ_DeployGate.SubjectFor(placement.m_MainItem, holoServer), pos, player);
					NBZ_Gate.Notify(player);
					return false;
				}
			}
		}

		return super.ActionConditionContinue(action_data);
	}

	override void OnFinishProgressServer(ActionData action_data)
	{
		PlaceObjectActionData placement = PlaceObjectActionData.Cast(action_data);
		if (placement && placement.m_MainItem && placement.m_Player)
		{
			PlayerBase player = PlayerBase.Cast(placement.m_Player);
			Hologram holoServer = null;
			if (player)
				holoServer = player.GetHologramServer();

			vector pos = placement.m_Position;
			if (!NBZ_DeployGate.HasPosition(pos) && holoServer)
				pos = holoServer.GetProjectionPosition();

			// Do not play the deploy sound/effects for a placement the base
			// class is about to refuse.
			if (NBZ_DeployGate.DeniedFor(placement.m_MainItem, holoServer, pos, true))
			{
				NBZ_Gate.LogDeny("deploy-finish-client-action", NBZ_DeployGate.SubjectFor(placement.m_MainItem, holoServer), pos, player);
				NBZ_Gate.Notify(player);
				return;
			}
		}

		super.OnFinishProgressServer(action_data);
	}
}
