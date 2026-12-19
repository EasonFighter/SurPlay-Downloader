#pragma once
#include <QString>
#include <QStringList>

namespace sp::mw {
inline constexpr const char *kCategories[] = { "全部", "正式版", "快照", "远古版", "愚人节" };
inline constexpr const char *kLoaders[] = { "原版", "fabric", "quilt", "forge", "neoforge" };

// 愚人节版本：Mojang 清单里 type 同样是 snapshot，只能按 id 认。
// 这份清单对应 2013 起的历次愚人节版本，另外用关键词兜底以后的新版本。
inline bool isAprilFools(const QString &id)
{
    static const QStringList exact{
        QStringLiteral("2.0"),
        QStringLiteral("15w14a"),
        QStringLiteral("1.RV-Pre1"),
        QStringLiteral("3D Shareware v1.34"),
        QStringLiteral("20w14infinite"),
        QStringLiteral("22w13oneBlockAtATime"),
        QStringLiteral("23w13a_or_b"),
        QStringLiteral("24w14potato"),
        QStringLiteral("25w14craftmine"),
    };
    if (exact.contains(id, Qt::CaseInsensitive))
        return true;
    const QString l = id.toLower();
    return l.contains("oneblockatatime") || l.contains("craftmine")
        || l.contains("potato") || l.contains("infinite")
        || l.contains("_or_b") || l.contains("shareware")
        || l.contains("rv-pre");
}

inline QString categoryOfType(const QString &type)
{
    if (type == "release") return "正式版";
    if (type == "snapshot") return "快照";
    if (type == "old_beta" || type == "old_alpha") return "远古版";
    return "其他";
}

inline QString majorOf(const QString &ver)
{
    const QStringList p = ver.split('.');
    if (p.size() >= 2 && p[0] == "1")
        return p[0] + "." + p[1];
    return p.isEmpty() ? ver : p[0];
}
} // namespace sp::mw
