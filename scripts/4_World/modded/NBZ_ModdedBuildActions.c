// ============================================================================
// NBZ_ModdedBuildActions.c - 4_World/modded
// H7/H8/H9/H11: building new parts and mounting barbed wire.
// Dismantle, destroy and pack are deliberately untouched (grandfathering).
// ============================================================================

modded class ConstructionBase
{
	override bool CanBuildPartEx(string partName, ConstructionPartBuildData data)
	{
		bool ok = super.CanBuildPartEx(partName, data);

		vector pos = vector.Zero;
		if (m_EntityParent)
			pos = m_EntityParent.GetPosition();

		if (data && NBZ_Gate.DenyConstruction(this, m_EntityParent, pos))
		{
			// Must be OR-ed after super: CanBuildPartEx resets the mask at entry.
			data.m_FailureReasonsMask = data.m_FailureReasonsMask | EConstructionInfoCategories.PART_CONFLICTED;
			return false;
		}

		return ok;
	}
}

modded class ActionBuildPart
{
	// Also covers ActionBuildPartNoTool through inheritance.
	override void OnFinishProgressServer(ActionData action_data)
	{
		if (g_Game.IsDedicatedServer() && action_data && action_data.m_Target)
		{
			Object targetObject = action_data.m_Target.GetObject();
			if (targetObject)
			{
				vector pos = targetObject.GetPosition();
				if (NBZ_Gate.DenyConstructionTarget(targetObject, pos))
				{
					PlayerBase player = PlayerBase.Cast(action_data.m_Player);
					NBZ_Gate.LogDeny("build-part-finish", targetObject, pos, player);
					NBZ_Gate.Notify(player);
					return;
				}
			}
		}

		super.OnFinishProgressServer(action_data);
	}
}

modded class ActionBuildPartHandsGeneric
{
	// Vanilla does not call super in these two methods. The modded super call
	// reaches the original hands-generic body, so we let vanilla validate
	// first and only then apply the zone check. See docs/IMPL_NOTES.md.
	override bool ActionCondition(PlayerBase player, ActionTarget target, ItemBase item)
	{
		if (!super.ActionCondition(player, target, item))
			return false;

		if (target)
		{
			Object targetObject = target.GetObject();
			if (targetObject)
			{
				vector pos = targetObject.GetPosition();
				if (NBZ_Gate.DenyConstructionTarget(targetObject, pos))
				{
					NBZ_Gate.Notify(PlayerBase.Cast(player));
					return false;
				}
			}
		}

		return true;
	}

	override bool ActionConditionContinue(ActionData action_data)
	{
		if (!super.ActionConditionContinue(action_data))
			return false;

		if (action_data && action_data.m_Target)
		{
			Object targetObject = action_data.m_Target.GetObject();
			if (targetObject)
			{
				vector pos = targetObject.GetPosition();
				if (NBZ_Gate.DenyConstructionTarget(targetObject, pos))
				{
					PlayerBase player = PlayerBase.Cast(action_data.m_Player);
					NBZ_Gate.Notify(player);
					return false;
				}
			}
		}

		return true;
	}
}

modded class ActionMountBarbedWire
{
	override bool ActionCondition(PlayerBase player, ActionTarget target, ItemBase item)
	{
		if (!super.ActionCondition(player, target, item))
			return false;

		if (NBZ_BarbedWireGate.Denied(target))
		{
			NBZ_Gate.Notify(PlayerBase.Cast(player));
			return false;
		}
		return true;
	}

	override void OnFinishProgressServer(ActionData action_data)
	{
		if (action_data && NBZ_BarbedWireGate.Denied(action_data.m_Target))
		{
			PlayerBase player = PlayerBase.Cast(action_data.m_Player);
			if (action_data.m_Target)
			{
				Object targetObject = action_data.m_Target.GetObject();
				if (targetObject)
					NBZ_Gate.LogDeny("barbed-wire-finish", targetObject, targetObject.GetPosition(), player);
			}
			NBZ_Gate.Notify(player);
			return;
		}

		super.OnFinishProgressServer(action_data);
	}
}

class NBZ_BarbedWireGate
{
	static bool Enabled()
	{
		if (g_Game.IsDedicatedServer())
		{
			NBZ_ZoneManager manager = NBZ_ZoneManager.Get();
			return manager && manager.GetBlockBarbedWire();
		}
		return NBZ_ClientCache.GetBlockBarbedWire();
	}

	static bool Denied(ActionTarget target)
	{
		if (!target)
			return false;
		Object targetObject = target.GetObject();
		if (!targetObject)
			return false;

		// PLAN failure policy: a missing manager on the server denies.
		if (g_Game.IsDedicatedServer() && !NBZ_ZoneManager.Get())
			return true;

		if (!Enabled())
			return false;
		return NBZ_Gate.DenyConstructionTarget(targetObject, targetObject.GetPosition());
	}
}
