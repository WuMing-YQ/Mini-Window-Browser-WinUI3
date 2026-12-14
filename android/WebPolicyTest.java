package io.miniwindow.screen;

public class WebPolicyTest {
    public static void main(String[] args) {
        String mobile = "https://m.bilibili.com/video/BV123?p=4&x=%26#reply";
        assert WebPolicy.destination(mobile, true).equals("https://www.bilibili.com/video/BV123?p=4&x=%26#reply");
        assert WebPolicy.destination(mobile, false).equals(mobile);
        assert WebPolicy.destination("http://M.BILIBILI.COM/space/123?x=1", true)
                .equals("https://space.bilibili.com/123?x=1");
        for (String other : new String[]{"https://example.org/?next="+mobile, "https://m.bilibili.com.example.org/",
                "https://m.bilibili.com@example.net/", "https://b23.tv/test"}) {
            assert WebPolicy.destination(other, true).equals(other);
            assert !WebPolicy.isLaunchPrompt(other, "打开 App");
        }
        assert WebPolicy.isLaunchPrompt(mobile, "是否打开哔哩哔哩 APP？");
        assert !WebPolicy.isLaunchPrompt(mobile, "是否退出登录？");
        String ua = WebPolicy.desktopAgent("Android Chrome/137.0.7110.0 Mobile");
        assert ua.contains("Chrome/137.0.0.0") && !ua.contains("Mobile") && !ua.contains("Android");
        System.out.println("WebPolicy tests passed");
    }
}
