#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine
)

$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public sealed partial class UOdWallet : UObject
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int Coins { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LastReceipt { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial string Label { get; set; }
    // NEW_FIELD

    internal int Calls;
    [UDelegate] public partial void CoinsChanged(int amount);
    [UFunction] public void ReceiveCoins(int amount) => LastReceipt = amount;

    [UFunction]
    public int Deposit(int delta)
    {
        Coins += delta;
        CoinsChanged(Coins);
        return Coins + 100 * GameEntry.Revision;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial string DescribeWallet(string prefix, ref int amount);

    private string DescribeWallet_Implementation(string prefix, ref int amount)
    {
        Calls++;
        amount += Coins;
        return $"{prefix}/{Label}/{GameEntry.Revision}";
    }
}
'@

$probe = @'
int expected = DistanceMoved switch { 0 => 17, 10 => 18, 35 => 19, _ => -1 };
            if (DistanceMoved == 0)
            {
                if (RetainedState != null) throw new InvalidDataException("The world reused a wallet.");
                var created = World.NewObject<UOdWallet>();
                created.Label = "shop";
                RetainedState = created;
                if (!ReferenceEquals(created, RetainedState)) throw new InvalidDataException("Lost the new wallet.");
            }
            if (RetainedState is not UOdWallet wallet || !wallet.IsValid() || !ReferenceEquals(wallet, RetainedState) ||
                wallet.Coins != expected || wallet.Label != "shop" || wallet.Calls != 0)
                throw new InvalidDataException("The active DLL did not acquire the retained wallet.");
            int amount = 3;
            if (wallet.DescribeWallet("balance", ref amount) != $"balance/shop/{GameEntry.Revision}" ||
                amount != expected + 3 || wallet.Calls != 1)
                throw new InvalidDataException("UObject BlueprintNativeEvent failed.");
            var before = GetActorLocation();
'@

& "$PSScriptRoot/Run-DynamicTests.ps1" @PSBoundParameters -Kind Objects -Source $source -Probe $probe
