using System.Runtime.InteropServices;

namespace U9GL.Core.Settings;

public static class ScreenShape
{
    public static string Name(int width, int height)
    {
        if (width <= 0 || height <= 0) return "";
        double r = (double)width / height;
        if (Near(r, 4.0 / 3.0)) return "4:3";
        if (Near(r, 5.0 / 4.0)) return "5:4";
        if (Near(r, 16.0 / 10.0)) return "16:10";
        if (Near(r, 16.0 / 9.0)) return "16:9";
        if (r is >= 2.3 and <= 2.45) return "21:9";
        if (Near(r, 32.0 / 9.0)) return "32:9";
        return "";
    }

    public static string Label(int width, int height)
    {
        string shape = Name(width, height);
        return shape.Length > 0 ? $"{width} × {height} ({shape})" : $"{width} × {height}";
    }

    private static bool Near(double ratio, double shape) => Math.Abs(ratio - shape) < 0.02;

    public static (int Width, int Height)? MainMonitor()
    {
        IntPtr dc = GetDC(IntPtr.Zero);
        if (dc == IntPtr.Zero) return null;
        try
        {
            int width = GetDeviceCaps(dc, DesktopHorzRes), height = GetDeviceCaps(dc, DesktopVertRes);
            return width > 0 && height > 0 ? (width, height) : null;
        }
        finally
        {
            ReleaseDC(IntPtr.Zero, dc);
        }
    }

    private const int DesktopVertRes = 117;
    private const int DesktopHorzRes = 118;

    [DllImport("user32.dll")]
    private static extern IntPtr GetDC(IntPtr window);

    [DllImport("user32.dll")]
    private static extern int ReleaseDC(IntPtr window, IntPtr dc);

    [DllImport("gdi32.dll")]
    private static extern int GetDeviceCaps(IntPtr dc, int index);
}
