using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    private readonly HudCanvas _hud = new();

    [UProperty(VisibleInstanceOnly = true)] public partial UPowerSummary? Summary { get; set; }

    private void CloseSummary()
    {
        if (Summary is not { } panel) return;
        panel.Close();
        Summary = null;
        World.GetPlayerController()?.SetInputModeGameOnly();
    }

    private void PresentHud(int flags, int prompt, bool showMove, float resetProgress)
    {
        var player = World.GetPlayerController();
        bool complete = (flags & Finished) != 0;
        if (!complete) CloseSummary();
        if (player == null || !player.TryGetHudSize(out int width, out int height)) return;
        _hud.Clear();
        float unit = MathF.Min(width / 920f, height / 900f);
        float w = width / unit, h = height / unit, cx = w * .5f, cy = h * .5f;
        const float margin = 32;
        float hold = Math.Clamp(resetProgress, 0, 1);
        bool charged = (flags & (AutoDoor | Powered2 | Plate)) != 0;
        FLinearColor ink = new(.006f, .016f, .027f, .88f), white = new(.94f, .98f, 1);
        FLinearColor soft = new(.56f, .70f, .77f), track = new(.14f, .22f, .26f);
        FLinearColor live = new(.16f, 1, .75f), amber = new(1, .55f, .13f);

        float Pixel(float value) => MathF.Floor(value * unit + .5f);
        void Fill(float x, float y, float sizeX, float sizeY, FLinearColor tint) =>
            _hud.DrawRect(Pixel(x), Pixel(y), MathF.Max(1, Pixel(sizeX)), MathF.Max(1, Pixel(sizeY)), tint);
        void Print(string text, float x, float y, float points, FLinearColor tint, bool center = false, bool bold = true) =>
            _hud.DrawText(text, Pixel(x), Pixel(y), Math.Clamp(points * unit, 6, 512), tint, center, bold, centerY: true);
        void Key(string caption, float x, float y, float size, FLinearColor tint)
        {
            Fill(x, y - 13, size, 26, tint);
            Print(caption, x + size * .5f, y, 12, ink, true);
        }
        void ResetHint(float x, float y)
        {
            Fill(x, y, 182, 48, ink);
            Key("R", x + 12, y + 24, 27, hold > 0 ? live : white);
            Print(complete ? "Hold to replay" : "Hold to reset", x + 50, y + 24, 13, white);
            if (hold > 0)
            {
                Fill(x, y + 45, 182, 3, track);
                Fill(x, y + 45, 182 * hold, 3, live);
            }
        }

        if (Encounter is Engaged or KnockedOut)
        {
            var threat = new FLinearColor(1f, .29f, .12f);
            Fill(cx - 232, margin, 464, 84, ink);
            Print("SUIT", cx - 210, margin + 25, 12, soft);
            Print($"{Integrity} / {MaxIntegrity}", cx - 35, margin + 25, 14, white, true);
            Print("SENTINEL", cx + 22, margin + 25, 12, soft);
            Print($"{Cells} / {TargetCells}", cx + 182, margin + 25, 14, white, true);
            Fill(cx - 210, margin + 48, 188, 9, track);
            if (Integrity > 0) Fill(cx - 210, margin + 48, 188f * Integrity / MaxIntegrity, 9, live);
            for (int i = 0; i < TargetCells; ++i)
                Fill(cx + 22 + i * 64, margin + 48, 59, 9, i < Cells ? threat : track);
            if (WarningLeft > 0) Fill(cx - 232, margin + 80, 464 * WarningLeft / WarningTime, 4, threat);
            if (Encounter == KnockedOut)
            {
                Fill(cx - 207, cy - 58, 414, 116, ink);
                Print("SIGNAL LOST", cx, cy - 21, 22, threat, true);
                Print("Hold R to retry", cx, cy + 20, 14, white, true);
                if (hold > 0) Fill(cx - 207, cy + 54, 414 * hold, 4, live);
            }
            else
            {
                var reticle = _guard ? live : _locked ? threat : white;
                float gap = 5 + FireDelay * 24;
                Fill(cx - gap - 9, cy - 1, 9, 2, reticle);
                Fill(cx + gap, cy - 1, 9, 2, reticle);
                Fill(cx - 1, cy - gap - 9, 2, 9, reticle);
                Fill(cx - 1, cy + gap, 2, 9, reticle);
                Fill(cx - 196, h - 105, 392, 70, ink);
                Print(_guard ? "SHIELD UP" : WarningLeft > 0 ? "PULSE INCOMING" : _locked ? "TARGET LOCKED" : "DISABLE THE SENTINEL",
                    cx, h - 83, 14, _guard ? live : WarningLeft > 0 ? threat : white, true);
                Print("LMB   Fire     /     RMB   Shield     /     Hold R   Reset", cx, h - 54, 12, soft, true);
            }
            player.SubmitHud(_hud);
            return;
        }
        if (complete)
        {
            Fill(0, 0, w, h, new(.004f, .017f, .028f, .72f));
            if (Summary == null)
            {
                var panel = World.CreateWidget<UPowerSummary>();
                string? record = null;
                if (World.HasLaunchFlag("ShiftChallenge") || World.HasLaunchFlag("ShiftCombat"))
                {
                    int elapsed = (int)Math.Clamp(State.RunSeconds * 1000.0, 1, int.MaxValue);
                    record = RecordChallenge("Challenge", elapsed, out int runs, out int best)
                        ? $"RUN {runs}     /     BEST {best / 1000f:0.00} s" : "RECORD NOT SAVED";
                }
                panel.Show(record);
                Summary = panel;
                player.SetInputModeGameAndUI();
            }
            player.SubmitHud(_hud);
            return;
        }

        int room = (flags & Third) != 0 ? 3 : (flags & Second) != 0 ? 2 : 1;
        Fill(margin, margin, 274, 75, ink);
        Print(room switch { 1 => "01", 2 => "02", _ => "03" }, margin + 39, margin + 35, 32, white, true);
        for (int i = 0; i < 3; ++i) Fill(margin + 14 + i * 18, margin + 61, 14, 3, i < room ? live : track);
        Fill(margin + 77, margin + 14, 1, 47, track);
        Print("POWER  SHIFT", margin + 95, margin + 23, 11, soft);
        Print("C#", margin + 244, margin + 23, 10, soft, true);
        Print(room switch { 1 => "Orientation", 2 => "Circuit", _ => "Counterweight" }, margin + 94, margin + 49, 17, white);

        float statusX = w - margin - 154;
        var lamp = charged ? live : soft;
        Fill(statusX, margin, 154, 42, ink);
        Fill(statusX + 15, margin + 13, 15, 2, lamp);
        Fill(statusX + 15, margin + 15, 2, 14, lamp);
        Fill(statusX + 28, margin + 15, 2, 14, lamp);
        if (!charged) Fill(statusX + 19, margin + 17, 7, 12, lamp);
        Print(charged ? "EXIT ONLINE" : "EXIT OFFLINE", statusX + 43, margin + 21, 12, lamp);
        ResetHint(w - margin - 182, h - margin - 48);
        Fill(cx - 3, cy - 3, 6, 6, ink);
        Fill(cx - 2, cy - 2, 4, 4, white);
        if (prompt is 1 or 2 or 3 or 5)
        {
            string action = prompt switch { 1 => "Press button", 2 => "Pick up crate", 3 => "Put down", _ => "Place on pad" };
            var highlight = prompt == 5 ? live : amber;
            Fill(cx - 13, cy - 1, 6, 2, highlight);
            Fill(cx + 7, cy - 1, 6, 2, highlight);
            Fill(cx - 96, cy + 65, 192, 48, ink);
            Key("E", cx - 84, cy + 89, 28, highlight);
            Print(action, cx - 44, cy + 89, 14, white);
        }
        else if (prompt is 4 or 6 or 7)
        {
            string hint = prompt switch
            {
                4 => "Blocked. Move to a clear spot.",
                6 => "Follow the cable to the switch.",
                _ => "Keep the pressure pad down."
            };
            Fill(cx - 178, cy + 65, 356, 48, ink);
            Print(hint, cx, cy + 89, 14, prompt == 4 ? amber : white, true);
        }
        else if (showMove && room == 1)
        {
            float y = h - margin - 24;
            Fill(cx - 179, y - 24, 358, 48, ink);
            Key("W A S D", cx - 166, y, 79, white);
            Print("Move", cx - 75, y, 13, white);
            Fill(cx - 9, y - 11, 1, 22, track);
            Key("MOUSE", cx + 14, y, 76, white);
            Print("Look", cx + 103, y, 13, white);
        }
        player.SubmitHud(_hud);
    }
}
