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
            var red = new FLinearColor(1, .109f, .045f);
            var ice = new FLinearColor(.11f, .82f, 1);
            var pulse = _blockedShot ? ice : red;
            bool warning = WarningLeft > 0 && _inRange;
            float flash = _impact / FeedbackTime;
            float charge = warning ? 1 - WarningLeft / WarningTime : 0;
            float rim = flash > 0 ? flash * .76f : _guard ? .20f : warning ? .07f + .24f * charge : 0;
            if (rim > 0)
            {
                var edge = flash > 0 ? pulse : _guard ? ice : red;
                if (flash > .55f)
                    Fill(0, 0, w, h, new(edge.R, edge.G, edge.B, (flash - .55f) * .30f));
                const int layers = 64;
                float spread = 32 + 85 * flash;
                for (int i = 0; i < layers; ++i)
                {
                    float k = 1 - (float)i / layers;
                    float d = Pixel(i * spread / layers);
                    float s = Pixel((i + 1) * spread / layers) - d;
                    if (s <= 0) continue;
                    var tint = new FLinearColor(edge.R, edge.G, edge.B, rim * k * k);
                    _hud.DrawRect(d, 0, s, height, tint);
                    _hud.DrawRect(width - d - s, 0, s, height, tint);
                    _hud.DrawRect(0, d, width, s, tint);
                    _hud.DrawRect(0, height - d - s, width, s, tint);
                }
            }
            // Keep the sightline free. The two status cards mirror the physical suit and drone.
            float right = w - margin - 268;
            var suit = _guard ? ice : Integrity < 15 ? red : live;
            Fill(margin, margin, 268, 87, ink);
            Fill(margin, margin, 4, 87, suit);
            Print("SUIT     /     HP", margin + 21, margin + 27, 13, soft);
            Print($"{Integrity} / {MaxIntegrity}", margin + 206, margin + 27, 18, white, true);
            for (int i = 0; i < MaxIntegrity; i++)
                Fill(margin + 21 + i * 7.6f, margin + 54, 6, 13,
                    i < Integrity ? suit : i < Integrity + _lostHp && flash > .45f ? white : track);
            Fill(right, margin, 268, 87, ink);
            Fill(right + 264, margin, 4, 87, red);
            Print("SENTINEL", right + 20, margin + 27, 15, white);
            Print($"{Cells} / {TargetCells}", right + 208, margin + 27, 17, red, true);
            for (int i = 0; i < TargetCells; ++i)
                Fill(right + 20 + i * 78, margin + 54, 73, 13, i < Cells ? red : track);

            if (Encounter == KnockedOut)
            {
                Fill(0, 0, w, h, new(.018f, .008f, .012f, .6f));
                Fill(cx - 228, cy - 98, 456, 196, ink);
                Fill(cx - 228, cy - 98, 456, 4, red);
                Print("SIGNAL LOST", cx, cy - 45, 26, white, true);
                Print("Hold RMB to block the red pulse.", cx, cy, 14, soft, true, false);
                Print("HOLD   R   TO RETRY", cx, cy + 53, 15, amber, true);
                if (hold > 0) Fill(cx - 228, cy + 93, 456 * hold, 5, amber);
            }
            else
            {
                var accent = _guard ? ice : warning ? red : _locked ? amber : white;
                bool projected = player.As<Orbit.Bindings.Native.Engine.APlayerControllerProxy>()
                    .ProjectWorldLocationToScreen(_dronePoint, out var screen, true);
                float dx = (float)screen.X / unit, dy = (float)screen.Y / unit;
                if (projected && _inSight && dx > 0 && dx < w && dy > 0 && dy < h)
                {
                    float span = Math.Clamp(w * 40 / Math.Max(1, _distance), 45, cx * .62f);
                    float ySpan = span * .57f;
                    for (int i = 0; i < 4; ++i)
                    {
                        float x = dx + ((i & 1) == 0 ? -span : span);
                        float y = dy + (i < 2 ? -ySpan : ySpan);
                        Fill(x - ((i & 1) == 0 ? 0 : 14), y, 16, 2, accent);
                        Fill(x, y - (i < 2 ? 0 : 12), 2, 14, accent);
                    }
                    if (dy > ySpan + 54 && dx > 56 && dx < w - 56)
                    {
                        Fill(dx - 56, dy - ySpan - 39, 112, 26, ink);
                        Print(_locked ? "LOCKED" : "SENTRY", dx, dy - ySpan - 26, 11, accent, true);
                    }
                }
                else if (warning)
                    Print("PULSE NEARBY", cx, margin + 40, 15, red, true);

                float gap = 6 + _fire * 72;
                Fill(cx - gap - 10, cy - 1, 10, 2, accent);
                Fill(cx + gap, cy - 1, 10, 2, accent);
                Fill(cx - 1, cy - gap - 10, 2, 10, accent);
                Fill(cx - 1, cy + gap, 2, 10, accent);
                Fill(cx - 1, cy - 1, 3, 3, white);
                if (_hit > 0)
                {
                    for (int i = 0; i < 4; i++)
                        for (int j = 0; j < 5; j++)
                        {
                            float d = 12 + j * 3 + _hit * 23;
                            Fill(cx + ((i & 1) == 0 ? -d : d) - 2, cy + (i < 2 ? -d : d) - 2, 4, 4, white);
                        }
                    Fill(cx + 45, cy - 46, 55, 28, ink);
                    Print("HIT", cx + 72, cy - 32, 14, white, true);
                }

                float alertY = h - 257;
                if (flash > 0)
                {
                    Fill(cx - 161, alertY, 322, 64, ink);
                    Fill(cx - 161, alertY, 6, 64, pulse);
                    Print(_blockedShot ? "PULSE BLOCKED" : $"PULSE HIT     -{_lostHp} HP", cx, alertY + 32, 20, pulse, true);
                }
                else if (warning)
                {
                    Fill(cx - 192, alertY, 384, 109, ink);
                    Fill(cx - 192, alertY, 384, 4, accent);
                    Print(_guard ? "SHIELD READY" : "INCOMING PULSE", cx - 167, alertY + 30, 18, accent);
                    Print($"{WarningLeft:0.0} s", cx + 138, alertY + 30, 17, white, true);
                    Fill(cx - 167, alertY + 53, 334, 7, track);
                    Fill(cx - 167, alertY + 53, 334 * charge, 7, accent);
                    Print(_guard ? "KEEP HOLDING RMB" : "HOLD RIGHT MOUSE TO BLOCK", cx, alertY + 84, 14, white, true);
                }
                Fill(cx - 219, h - 105, 438, 70, ink);
                Print(_guard ? "SHIELD UP    /    RELEASE TO FIRE" : "DISABLE THE SENTINEL", cx, h - 83, 14, _guard ? ice : white, true);
                Print("LMB   Fire     /     RMB   Shield     /     Hold R   Reset", cx, h - 54, 13, soft, true);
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
        if (_victory > 0)
        {
            Fill(cx - 172, cy - 126, 344, 50, ink);
            Print("SENTINEL DISABLED", cx, cy - 101, 17, live, true);
        }
        player.SubmitHud(_hud);
    }
}
