namespace Orbit.Contracts;

public struct MonsterState
{
    // EndPlay can run after UE invalidates the native property owner. This is only for lifecycle evidence.
    public int LastObservedHealth;
    public int Ticks;
    public int Begins;
    public int Reloads;
}
