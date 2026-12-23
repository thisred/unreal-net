namespace Orbit.Host;

public static partial class Entry
{
    static partial void AfterStart(WorldSession session, int operation, uint mount)
    {
        if (operation == 0)
        {
            session.AttachPanel(mount);
        }
    }

    static partial void DispatchExtension(WorldSession session, int operation, int slot, ref bool handled)
    {
        switch (operation)
        {
            case -2:
                session.AttachPanel(unchecked((uint)slot));
                break;
            case -3:
                session.DetachPanel(unchecked((uint)slot));
                break;
            case >= 2:
                session.Dispatch(slot, operation - 2);
                break;
            default:
                return;
        }
        handled = true;
    }

    static partial void AfterDispatch(WorldSession session)
    {
        session.VerifyUnloads();
    }
}
