using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.Json;

static class Lang
{
    static Dictionary<string, string> Read(string code)
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(code + ".json");
        if (stream == null) return null;
        using var doc = JsonDocument.Parse(stream);
        return doc.RootElement.GetProperty("texts").Deserialize<Dictionary<string, string>>();
    }

    public static readonly Dictionary<string, string> Texts = Read("en");
    static Lang()
    {
        string code = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName;
        if (code != "en" && Read(code == "zh" ? "zh-Hans" : code) is { } local)
            foreach (var pair in local) Texts[pair.Key] = pair.Value;
    }
    public static string L(string key) => Texts.GetValueOrDefault(key, key);
}

static unsafe class Program
{
    // Blittable layout shared with cat.h. No marshaling or allocation of the GPU buffers per tick.
    [StructLayout(LayoutKind.Sequential)]
    struct Pointer { public double x, y; public int held, clicks; public double scroll; }
    [StructLayout(LayoutKind.Sequential)]
    struct Frame
    {
        public Uniforms uniforms;
        public fixed float prim[100 * 20];
        public double x, y;
        public float size, toyX, toyY, toyScale, toyTurn;
        public int toy;
    }

    [DllImport("catwayland")]
    static extern int cat_run(string directory, string labels, int background, int consent, int quit,
        delegate* unmanaged<Frame*, Pointer*, double, int, int, int, int> step);
    [DllImport("catwayland")]
    static extern void cat_sound(string name);

    static readonly Follower cat = new Follower();

    [UnmanagedCallersOnly]
    static int Step(Frame* frame, Pointer* input, double dt, int style, int toy, int naps)
    {
        var mouse = new MouseSample {
            p = new P2(input->x, -input->y), scroll = input->scroll,
            left = (input->held & 1) != 0, right = (input->held & 2) != 0, other = (input->held & 4) != 0,
            leftClicks = input->clicks & 1, rightClicks = (input->clicks >> 1) & 1, otherClicks = (input->clicks >> 2) & 1,
            busy = false, typed = false, small = false, volume = null
        };
        if (dt == 0) { cat.jump(mouse.p); dt = 1.0 / 60; }
        cat.size = frame->size;
        cat.toy = (Plaything)toy;
        cat.allowSleep = naps != 0;
        cat.step(dt, mouse);
        var a = cat.anim;
        if (cat.cue is Act cue) cat_sound(cue switch {
            Act.leftPaw or Act.bothPaws => "tap", Act.rightPaw => "tap2", _ => cue.ToString()
        });
        var rig = Rig.Build(a.pose, Style.Builtins[style], a.heading + a.spin, a.eyes, -1, a.time);
        frame->x = cat.pos.x;
        frame->y = -cat.pos.y;
        frame->uniforms = rig.u;
        CollectionsMarshal.AsSpan(rig.prims).CopyTo(new Span<Prim>(frame->prim, 100));
        frame->toy = 0;
        if (a.toyShow >= 0.02f)
        {
            var s = a.toy.At(a.toyTime);
            float c = M.cos(a.heading), h = M.sin(a.heading);
            frame->toy = (int)a.toy;
            frame->toyX = Rig.OriginX + s.p.x * c - s.p.y * h;
            frame->toyY = Rig.OriginY + (s.p.x * h + s.p.y * c) * 0.42f + s.p.z * 0.9075f;
            frame->toyScale = s.back ? -a.toyShow : a.toyShow;
            frame->toyTurn = c <= 0 ? -s.turn : s.turn;
        }
        return a.act == Act.sleep ? 55 : cat.idle > 1.5 && a.act != Act.play ? 33 : 16;
    }

    static int Main(string[] args)
    {
        const string usage = "Usage: cat-cursor [--background] [--allow-screencast] | --quit\n" +
            "On niri, --allow-screencast consents to local PipeWire monitor streams for cursor metadata.\n" +
            "Without it, start from the settings window. Run again to show settings.";
        if (args is ["--help"] or ["-h"]) { Console.WriteLine(usage); return 0; }
        bool quit = args is ["--quit"];
        if (!quit && args.Any(a => a != "--background" && a != "--allow-screencast"))
        { Console.Error.WriteLine(usage); return 2; }
        var labels = JsonSerializer.Serialize(new {
            styles = Style.Builtins.Select(s => s.Title),
            toys = Enum.GetNames<Plaything>().Select(t => Lang.L("toy." + t)),
            texts = Lang.Texts
        });
        return cat_run(AppContext.BaseDirectory, labels, args.Contains("--background") ? 1 : 0,
            args.Contains("--allow-screencast") ? 1 : 0, quit ? 1 : 0, &Step);
    }
}
