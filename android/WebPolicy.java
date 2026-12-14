package io.miniwindow.screen;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

final class WebPolicy {
    private static final Pattern CHROME = Pattern.compile("Chrome/([0-9]+)");
    private static final Pattern MOBILE_BILI = Pattern.compile(
        "^https?://m\\.bilibili\\.com(?=[/?#]|$)", Pattern.CASE_INSENSITIVE);
    private static final Pattern BILI = Pattern.compile(
        "^https?://(?:[a-z0-9-]+\\.)*bilibili\\.com(?=[/?#]|$)", Pattern.CASE_INSENSITIVE);

    static String desktopAgent(String mobileAgent) {
        Matcher chrome = CHROME.matcher(mobileAgent);
        String version = chrome.find() ? chrome.group(1) : "120";
        return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 " +
               "(KHTML, like Gecko) Chrome/" + version + ".0.0.0 Safari/537.36";
    }

    static String destination(String url, boolean desktop) {
        if (!desktop) return url;
        Matcher host = MOBILE_BILI.matcher(url);
        if (!host.find()) return url;
        String suffix = url.substring(host.end());
        if (suffix.startsWith("/space/"))
            return "https://space.bilibili.com/" + suffix.substring("/space/".length());
        return "https://www.bilibili.com" + suffix;
    }

    static boolean isBili(String url) {
        return url != null && BILI.matcher(url).find();
    }

    static boolean isLaunchPrompt(String url, String message) {
        if (!isBili(url) || message == null) return false;
        String text = message.toLowerCase(java.util.Locale.ROOT).replace(" ", "");
        return (text.contains("打开") || text.contains("唤起") || text.contains("跳转到"))
            && (text.contains("app") || text.contains("客户端") || text.contains("哔哩哔哩"));
    }

    private WebPolicy() {}
}
