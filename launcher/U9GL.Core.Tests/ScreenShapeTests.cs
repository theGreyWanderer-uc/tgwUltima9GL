using U9GL.Core.Settings;

namespace U9GL.Core.Tests;

[TestClass]
public sealed class ScreenShapeTests
{
    [TestMethod]
    [DataRow(640, 480, "4:3")]
    [DataRow(1600, 1200, "4:3")]
    [DataRow(1280, 1024, "5:4")]
    [DataRow(1920, 1200, "16:10")]
    [DataRow(856, 480, "16:9")]
    [DataRow(1920, 1080, "16:9")]
    [DataRow(2560, 1080, "21:9")]
    [DataRow(3440, 1440, "21:9")]
    [DataRow(3840, 1600, "21:9")]
    [DataRow(5120, 2160, "21:9")]
    [DataRow(3840, 1080, "32:9")]
    [DataRow(5120, 1440, "32:9")]
    [DataRow(1000, 1000, "")]
    [DataRow(0, 480, "")]
    public void NamesTheUsualShapes(int width, int height, string shape) =>
        Assert.AreEqual(shape, ScreenShape.Name(width, height));

    [TestMethod]
    public void LabelCarriesTheShapeOnlyWhenItHasAName()
    {
        Assert.AreEqual("2560 × 1080 (21:9)", ScreenShape.Label(2560, 1080));
        Assert.AreEqual("1000 × 1000", ScreenShape.Label(1000, 1000));
    }

    [TestMethod]
    public void EveryListedResolutionIsNamed()
    {
        foreach (var choice in SettingsCatalog.ById("resolution").Choices)
            StringAssert.Contains(choice.Label, ":", choice.Label);
    }
}
