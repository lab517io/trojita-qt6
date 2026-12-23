/* Copyright (C) 2026 Dmytro Bogovych

   This file is part of the Trojita Qt IMAP e-mail client,
   http://trojita.flaska.net/

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; either version 2 of
   the License or (at your option) version 3 or any later version
   accepted by the membership of KDE e.V. (or its successor approved
   by the membership of KDE e.V.), which shall act as a proxy
   defined in Section 14 of version 3 of the license.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "HtmlDocument.h"
#include <algorithm>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QSet>
#include <QTextBoundaryFinder>
#include <container_qpainter.h>
#include <container_qpainter_p.h>
#include <gumbo.h>
#include <litehtml.h>
#include <litehtml/master_css.h>

namespace
{

/** @short WebKit used to have a limit of 512; each level needs several stack frames in litehtml */
const int maxTreeDepth = 400;
/** @short Many tags are closed implicitly, so the difference between opening and closing tags is just a rough estimate */
const int maxUnclosedTags = 3000;
/** @short The CSS parser is recursive, too */
const int maxCssNesting = 200;
/** @short How many boxes can be laid out before giving up

A huge message has got something like 100 thousand of these, and a computer from 2020 can process a few millions per second.
*/
const size_t maxRenderCalls = 3 * 1000 * 1000;
/** @short An innocent-looking width="999999999" shall not break the painting */
const int maxDimension = 1 << 23;

bool isCssTooComplex(const char *css)
{
    int depth = 0;
    for (; *css; ++css) {
        switch (*css) {
        case '(':
        case '[':
        case '{':
            if (++depth > maxCssNesting)
                return true;
            break;
        case ')':
        case ']':
        case '}':
            depth = qMax(0, depth - 1);
            break;
        }
    }
    return false;
}

QRectF toRectF(const litehtml::position &p)
{
    return QRectF(p.x, p.y, p.width, p.height);
}

QColor toColor(const litehtml::web_color &c)
{
    return QColor(c.red, c.green, c.blue, c.alpha);
}

QPainter *toPainter(litehtml::uint_ptr hdc)
{
    return reinterpret_cast<QPainter *>(hdc);
}

template <typename Gradient, typename Points>
void setGradientColors(Gradient &gradient, const Points &points)
{
    for (const auto &point : points) {
        gradient.setColorAt(qBound(0.0, static_cast<double>(point.offset), 1.0), toColor(point.color));
    }
}

/** @short Default style for obsolete, but still very popular HTML features which are not supported by litehtml */
QString legacyCss(const QString &html)
{
    QString res = QStringLiteral(
                "hr { border: 0; border-top: 1px solid #a0a0a0; }\n"
                "tt, code, kbd, samp { font-family: monospace; }\n"
                // Unlike text-align, these also affect tables and blocks, and are not inherited by the content of a table
                "center > table, center > div, [align=center] > table, [align=center] > div, [align=middle] > table"
                " { margin-left: auto; margin-right: auto; }\n"
                "[align=right] > table { margin-left: auto; }\n"
                "center > table, [align=center] > table, [align=middle] > table, [align=right] > table { text-align: left; }\n"
                "[dir=rtl] { text-align: right; }\n");
    static const QRegularExpression paddingRe(QStringLiteral("\\bcellpadding\\s*=\\s*[\"']?\\s*(\\d{1,3})\\b"),
                                              QRegularExpression::CaseInsensitiveOption);
    QSet<int> paddings;
    auto it = paddingRe.globalMatch(html);
    while (it.hasNext() && paddings.size() < 20)
        paddings.insert(it.next().captured(1).toInt());
    for (const int padding : std::as_const(paddings)) {
        res += QStringLiteral("table[cellpadding=\"%1\"] > tbody > tr > td, table[cellpadding=\"%1\"] > tbody > tr > th,"
                              "table[cellpadding=\"%1\"] > thead > tr > td, table[cellpadding=\"%1\"] > thead > tr > th"
                              " { padding: %1px; }\n").arg(padding);
    }
    return res;
}

/** @short Font for source code and plaintext mails; some platforms return a proportional one */
QString monospaceFamily()
{
    const QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    return QFontInfo(font).fixedPitch() ? font.family() : QStringLiteral("DejaVu Sans Mono,Liberation Mono,Noto Sans Mono,Courier New");
}

/** @short The litehtml's interface to the outside world

Most of the work is delegated to the implementation from qlitehtml. This class adds a couple of features which are missing in there.
*/
class Container : public litehtml::document_container
{
public:
    DocumentContainerPrivate base;
    QPainter *painter = nullptr;
    int clipDepth = 0;

    litehtml::uint_ptr create_font(const litehtml::font_description &descr, const litehtml::document *doc, litehtml::font_metrics *fm) override
    {
        litehtml::font_description fixed(descr);
        QStringList families;
        const auto original = QString::fromStdString(descr.family).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const auto &item : original) {
            QString name = item.trimmed();
            name.remove(QLatin1Char('"'));
            name.remove(QLatin1Char('\''));
            const QString lower = name.toLower();
            if (lower == QLatin1String("monospace")) {
                name = monospaceFamily();
            } else if (lower == QLatin1String("sans-serif") || lower == QLatin1String("system-ui")
                       || lower == QLatin1String("-apple-system") || lower == QLatin1String("blinkmacsystemfont")) {
                name = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
            }
            families << name;
        }
        fixed.family = families.join(QLatin1Char(',')).toStdString();
        // QFont cannot do anything smaller, and it would complain loudly
        fixed.size = qBound(1.0f, static_cast<float>(descr.size), 2000.0f);
        fixed.weight = qBound(1, descr.weight, 999);
        return base.create_font(fixed, doc, fm);
    }
    void delete_font(litehtml::uint_ptr hFont) override { base.delete_font(hFont); }
    litehtml::pixel_t text_width(const char *text, litehtml::uint_ptr hFont) override { return base.text_width(text, hFont); }
    void draw_text(litehtml::uint_ptr hdc, const char *text, litehtml::uint_ptr hFont, litehtml::web_color color,
                   const litehtml::position &pos) override
    {
        base.draw_text(hdc, text, hFont, color, pos);
    }
    litehtml::pixel_t pt_to_px(float pt) const override
    {
        // The CSS way, no matter what the DPI is. That's also what browsers do.
        return pt * 96 / 72;
    }
    litehtml::pixel_t get_default_font_size() const override { return 16; }
    const char *get_default_font_name() const override { return base.get_default_font_name(); }

    void draw_list_marker(litehtml::uint_ptr hdc, const litehtml::list_marker &marker) override
    {
        const bool simple = !marker.image.empty() || marker.marker_type == litehtml::list_style_type_disc
                || marker.marker_type == litehtml::list_style_type_circle || marker.marker_type == litehtml::list_style_type_square;
        if (simple || !marker.font) {
            base.draw_list_marker(hdc, marker);
            return;
        }
        // litehtml usually turns numbers into a text, so this is just a safety net
        auto p = toPainter(hdc);
        p->setFont(*reinterpret_cast<QFont *>(marker.font));
        p->setPen(toColor(marker.color));
        p->drawText(toRectF(marker.pos), Qt::AlignRight | Qt::TextDontClip, QString::number(marker.index) + QLatin1Char('.'));
    }

    void load_image(const char *src, const char *baseurl, bool redraw_on_ready) override
    {
        if (src && *src)
            base.load_image(src, baseurl, redraw_on_ready);
    }
    void get_image_size(const char *src, const char *baseurl, litehtml::size &sz) override
    {
        base.get_image_size(src, baseurl, sz);
    }

    void draw_image(litehtml::uint_ptr hdc, const litehtml::background_layer &layer, const std::string &url,
                    const std::string &base_url) override
    {
        if (layer.repeat == litehtml::background_repeat_no_repeat && !layer.is_root) {
            base.draw_image(hdc, layer, url, base_url);
            return;
        }
        const QPixmap pixmap = base.getPixmap(QString::fromStdString(url), QString::fromStdString(base_url));
        const QRectF tile = toRectF(layer.origin_box);
        if (pixmap.isNull() || tile.width() < 1 || tile.height() < 1)
            return;
        auto p = toPainter(hdc);
        p->save();
        QRectF area = layer.is_root ? p->clipBoundingRect() : toRectF(layer.border_box);
        if (!layer.is_root)
            clipTo(p, layer);
        if (layer.repeat == litehtml::background_repeat_no_repeat || layer.repeat == litehtml::background_repeat_repeat_x) {
            area.setTop(tile.top());
            area.setHeight(tile.height());
        }
        if (layer.repeat == litehtml::background_repeat_no_repeat || layer.repeat == litehtml::background_repeat_repeat_y) {
            area.setLeft(tile.left());
            area.setWidth(tile.width());
        }
        QBrush brush(pixmap);
        brush.setTransform(QTransform::fromTranslate(tile.x(), tile.y())
                           .scale(tile.width() / pixmap.width(), tile.height() / pixmap.height()));
        p->fillRect(area, brush);
        p->restore();
    }

    void draw_solid_fill(litehtml::uint_ptr hdc, const litehtml::background_layer &layer, const litehtml::web_color &color) override
    {
        fill(hdc, layer, toColor(color));
    }
    void draw_linear_gradient(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                              const litehtml::background_layer::linear_gradient &gradient) override
    {
        QLinearGradient g(gradient.start.x, gradient.start.y, gradient.end.x, gradient.end.y);
        setGradientColors(g, gradient.color_points);
        fill(hdc, layer, g);
    }
    void draw_radial_gradient(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                              const litehtml::background_layer::radial_gradient &gradient) override
    {
        QRadialGradient g(gradient.position.x, gradient.position.y, qMax(1.0f, qMax<float>(gradient.radius.x, gradient.radius.y)));
        setGradientColors(g, gradient.color_points);
        fill(hdc, layer, g);
    }
    void draw_conic_gradient(litehtml::uint_ptr hdc, const litehtml::background_layer &layer,
                             const litehtml::background_layer::conic_gradient &gradient) override
    {
        // nobody uses these in e-mails, but the text might rely on some background being present
        if (!gradient.color_points.empty())
            fill(hdc, layer, toColor(gradient.color_points.front().color));
    }
    void draw_borders(litehtml::uint_ptr hdc, const litehtml::borders &borders, const litehtml::position &draw_pos, bool root) override
    {
        // qlitehtml centers the pen on the edge of the box, CSS wants the border to be inside of it.
        // Straight borders are simple, so let's draw them properly.
        const auto &r = borders.radius;
        if (r.top_left_x > 0 || r.top_right_x > 0 || r.bottom_left_x > 0 || r.bottom_right_x > 0) {
            litehtml::position inner(draw_pos);
            inner.x += borders.left.width / 2;
            inner.y += borders.top.width / 2;
            inner.width -= (borders.left.width + borders.right.width) / 2;
            inner.height -= (borders.top.width + borders.bottom.width) / 2;
            base.draw_borders(hdc, borders, inner, root);
            return;
        }
        auto p = toPainter(hdc);
        const QRectF box = toRectF(draw_pos);
        drawEdge(p, borders.top, QRectF(box.left(), box.top(), box.width(), borders.top.width), Qt::Horizontal);
        drawEdge(p, borders.bottom, QRectF(box.left(), box.bottom() - borders.bottom.width, box.width(), borders.bottom.width),
                 Qt::Horizontal);
        drawEdge(p, borders.left, QRectF(box.left(), box.top(), borders.left.width, box.height()), Qt::Vertical);
        drawEdge(p, borders.right, QRectF(box.right() - borders.right.width, box.top(), borders.right.width, box.height()),
                 Qt::Vertical);
    }

    void set_caption(const char *caption) override { base.set_caption(caption); }
    void set_base_url(const char *base_url) override { base.set_base_url(base_url); }
    void link(const std::shared_ptr<litehtml::document> &, const litehtml::element::ptr &) override {}
    void on_anchor_click(const char *, const litehtml::element::ptr &) override {}
    void on_mouse_event(const litehtml::element::ptr &, litehtml::mouse_event) override {}
    void set_cursor(const char *) override {}

    void transform_text(litehtml::string &text, litehtml::text_transform tt) override
    {
        QString s = QString::fromStdString(text);
        switch (tt) {
        case litehtml::text_transform_uppercase:
            s = s.toUpper();
            break;
        case litehtml::text_transform_lowercase:
            s = s.toLower();
            break;
        case litehtml::text_transform_capitalize:
            if (!s.isEmpty())
                s[0] = s[0].toUpper();
            break;
        default:
            break;
        }
        text = s.toStdString();
    }

    void import_css(litehtml::string &text, const litehtml::string &url, litehtml::string &baseurl) override
    {
        base.import_css(text, url, baseurl);
        if (isCssTooComplex(text.c_str()))
            text.clear();
    }

    void set_clip(const litehtml::position &pos, const litehtml::border_radiuses &) override
    {
        if (!painter)
            return;
        painter->save();
        ++clipDepth;
        painter->setClipRect(toRectF(pos), Qt::IntersectClip);
    }
    void del_clip() override
    {
        if (!painter || !clipDepth)
            return;
        --clipDepth;
        painter->restore();
    }

    void get_viewport(litehtml::position &viewport) const override { base.get_viewport(viewport); }
    litehtml::element::ptr create_element(const char *, const litehtml::string_map &, const std::shared_ptr<litehtml::document> &) override
    {
        return {};
    }
    void get_media_features(litehtml::media_features &media) const override
    {
        media.type = litehtml::media_type_screen;
        media.width = base.m_clientRect.width();
        media.height = base.m_clientRect.height();
        media.device_width = media.width;
        media.device_height = media.height;
        media.color = 8;
        media.color_index = 0;
        media.monochrome = 0;
        media.resolution = 96;
    }
    void get_language(litehtml::string &language, litehtml::string &culture) const override
    {
        language = "en";
        culture.clear();
    }

    void split_text(const char *text, const std::function<void(const char *)> &on_word,
                    const std::function<void(const char *)> &on_space) override
    {
        // litehtml doesn't support "word-wrap: break-word", and e-mails are full of insanely long URLs.
        // Lines can be broken between two adjacent words, so let's just make sure that the words are short.
        static const int longestWord = 60;
        static const int chunkSize = 20;
        litehtml::document_container::split_text(text, [&on_word](const char *raw) {
            if (qstrlen(raw) <= static_cast<uint>(longestWord)) {
                on_word(raw);
                return;
            }
            const QString word = QString::fromUtf8(raw);
            if (word.size() <= longestWord) {
                on_word(raw);
                return;
            }
            QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, word);
            int start = 0;
            while (start < word.size()) {
                int end = word.size();
                if (end - start > chunkSize) {
                    finder.setPosition(start + chunkSize);
                    if (!finder.isAtBoundary())
                        finder.toNextBoundary();
                    if (finder.position() > start)
                        end = finder.position();
                }
                on_word(word.mid(start, end - start).toUtf8().constData());
                start = end;
            }
        }, on_space);
    }

private:
    static void clipTo(QPainter *p, const litehtml::background_layer &layer)
    {
        p->setClipRect(toRectF(layer.clip_box), Qt::IntersectClip);
        const auto &r = layer.border_radius;
        if (r.top_left_x > 0 || r.top_right_x > 0 || r.bottom_left_x > 0 || r.bottom_right_x > 0) {
            QPainterPath path;
            const QRectF box = toRectF(layer.border_box);
            const qreal rx = qMin<qreal>(box.width() / 2, std::max({r.top_left_x, r.top_right_x, r.bottom_left_x, r.bottom_right_x}));
            const qreal ry = qMin<qreal>(box.height() / 2, std::max({r.top_left_y, r.top_right_y, r.bottom_left_y, r.bottom_right_y}));
            path.addRoundedRect(box, rx, ry);
            p->setClipPath(path, Qt::IntersectClip);
        }
    }

    static void fill(litehtml::uint_ptr hdc, const litehtml::background_layer &layer, const QBrush &brush)
    {
        auto p = toPainter(hdc);
        p->save();
        if (layer.is_root) {
            // The background of <body> covers everything
            p->fillRect(p->clipBoundingRect(), brush);
        } else {
            clipTo(p, layer);
            p->fillRect(toRectF(layer.border_box), brush);
        }
        p->restore();
    }

    static void drawEdge(QPainter *p, const litehtml::border &border, const QRectF &rect, const Qt::Orientation orientation)
    {
        if (border.width <= 0 || border.style == litehtml::border_style_none || border.style == litehtml::border_style_hidden)
            return;
        const QColor color = toColor(border.color);
        if (border.style != litehtml::border_style_dotted && border.style != litehtml::border_style_dashed) {
            p->fillRect(rect, color);
            return;
        }
        p->setPen(QPen(color, border.width, border.style == litehtml::border_style_dotted ? Qt::DotLine : Qt::DashLine, Qt::FlatCap));
        if (orientation == Qt::Horizontal)
            p->drawLine(QPointF(rect.left(), rect.center().y()), QPointF(rect.right(), rect.center().y()));
        else
            p->drawLine(QPointF(rect.center().x(), rect.top()), QPointF(rect.center().x(), rect.bottom()));
    }
};

}

namespace Gui
{

class HtmlDocument::Private
{
public:
    /** @short A piece of text or an image */
    struct Leaf {
        litehtml::element::ptr element;
        int start;
        int length;
        bool visible;
        bool isImage;
        QRectF rect;
    };
    /** @short Something like a button; the whole area is clickable, not just the text */
    struct BlockAnchor {
        litehtml::element::ptr element;
        QRectF rect;
    };

    Container container;
    QPalette palette;
    QString source;
    QString userCss;
    std::vector<Leaf> leaves;
    std::vector<BlockAnchor> blockAnchors;
    QString text;
    /** @short Used only when extracting the text; spaces at the end of a block are not visible unless it's a <pre> */
    bool endsWithCollapsibleSpace = false;
    int selectionFrom = 0;
    int selectionTo = 0;
    QVector<QRectF> selection;
    QString highlightedText;
    QTextDocument::FindFlags highlightFlags;
    QVector<QRectF> highlight;

    litehtml::document::ptr doc() const { return container.base.m_document; }

    void setViewportWidth(const int width)
    {
        // vh units and percentual heights have no meaning when the widget is as tall as its contents
        container.base.m_clientRect = QRect(0, 0, width, 600);
    }

    void clear()
    {
        leaves.clear();
        blockAnchors.clear();
        text.clear();
        endsWithCollapsibleSpace = false;
        selection.clear();
        highlight.clear();
        container.base.m_document.reset();
        container.base.m_baseUrl.clear();
    }

    void build()
    {
        clear();
        const QString masterCss = QString::fromUtf8(litehtml::master_css) + legacyCss(source) + userCss;
        // litehtml::encoding::utf_8 is a must; otherwise, it would believe whatever is in the <meta> tag
        container.base.m_document = litehtml::document::createFromString(
                    litehtml::estring(source.toStdString(), litehtml::encoding::utf_8, litehtml::confidence::certain),
                    &container, masterCss.toStdString());
        if (!doc() || !doc()->root())
            return;
        walk(doc()->root(), true);
        // Nobody wants to copy or quote the empty lines at the very end
        while (text.endsWith(QLatin1Char('\n')))
            text.chop(1);
        selectionFrom = qMin<int>(selectionFrom, text.size());
        selectionTo = qMin<int>(selectionTo, text.size());
    }

    void requireNewline()
    {
        if (endsWithCollapsibleSpace)
            text.chop(1);
        endsWithCollapsibleSpace = false;
        if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n')))
            text += QLatin1Char('\n');
    }

    static bool isInline(const litehtml::style_display display)
    {
        switch (display) {
        case litehtml::display_inline:
        case litehtml::display_inline_block:
        case litehtml::display_inline_table:
        case litehtml::display_inline_flex:
        case litehtml::display_inline_text:
        case litehtml::display_table_cell:
            return true;
        default:
            return false;
        }
    }

    void walk(const litehtml::element::ptr &element, const bool parentVisible)
    {
        if (element->is_text() || element->children().empty()) {
            visitLeaf(element, parentVisible);
            return;
        }

        const auto display = element->css().get_display();
        // The quote characters of a plaintext mail are not shown, but they are important when copying stuff
        const char *className = element->get_attr("class");
        const bool quoteMarks = className && !qstrcmp(className, "quotemarks");
        const bool visible = parentVisible && (display != litehtml::display_none || quoteMarks);
        if (!visible)
            return;

        const bool block = !quoteMarks && !isInline(display);
        if (block)
            requireNewline();
        else if (display == litehtml::display_table_cell && !text.isEmpty() && !text.endsWith(QLatin1Char('\n'))
                 && !text.endsWith(QLatin1Char(' ')))
            text += QLatin1Char(' ');
        if (element->tag() == litehtml::_a_ && !(display == litehtml::display_inline) && element->get_attr("href"))
            blockAnchors.push_back({element, {}});

        for (const auto &child : element->children())
            walk(child, visible);

        if (block) {
            requireNewline();
            if (element->tag() == litehtml::_p_ && !text.isEmpty() && !text.endsWith(QLatin1String("\n\n")))
                text += QLatin1Char('\n');
        }
    }

    static bool isGenerated(const litehtml::element::ptr &element)
    {
        const auto parent = element->parent();
        return parent && (parent->tag() == litehtml::__tag_before_ || parent->tag() == litehtml::__tag_after_);
    }

    void visitLeaf(const litehtml::element::ptr &element, const bool parentVisible)
    {
        if (!parentVisible)
            return;
        if (element->tag() == litehtml::_br_) {
            if (endsWithCollapsibleSpace)
                text.chop(1);
            endsWithCollapsibleSpace = false;
            text += QLatin1Char('\n');
            return;
        }
        if (isGenerated(element)) {
            // The CSS content: it can be clicked, but it's not a part of the text
            leaves.push_back({element, static_cast<int>(text.size()), 0, true, false, {}});
            return;
        }
        if (!element->is_text()) {
            if (element->tag() == litehtml::_img_ && element->css().get_display() != litehtml::display_none)
                leaves.push_back({element, static_cast<int>(text.size()), 0, true, true, {}});
            return;
        }
        std::string raw;
        element->get_text(raw);
        QString str = QString::fromStdString(raw);
        if (str.isEmpty())
            return;
        if (element->is_white_space()) {
            if (text.isEmpty() || text.back().isSpace())
                return;
            str = QStringLiteral(" ");
        }
        endsWithCollapsibleSpace = element->is_white_space();
        str.replace(QChar::Nbsp, QLatin1Char(' '));
        bool visible = true;
        for (auto parent = element->parent(); parent; parent = parent->parent()) {
            if (parent->css().get_display() == litehtml::display_none) {
                visible = false;
                break;
            }
            if (!isInline(parent->css().get_display()))
                break;
        }
        leaves.push_back({element, static_cast<int>(text.size()), static_cast<int>(str.size()), visible, false, {}});
        text += str;
    }

    QVector<QRectF> rectsFor(const int from, const int to) const
    {
        QVector<QRectF> res;
        if (from >= to)
            return res;
        auto it = std::lower_bound(leaves.begin(), leaves.end(), from, [](const Leaf &leaf, const int pos) {
            return leaf.start + leaf.length <= pos;
        });
        for (; it != leaves.end() && it->start < to; ++it) {
            if (!it->visible || !it->length || it->rect.isEmpty())
                continue;
            QRectF rect = it->rect;
            const int first = qMax(0, from - it->start);
            const int last = qMin(it->length, to - it->start);
            if (first > 0 || last < it->length) {
                const auto fontPtr = it->element->css().get_font();
                if (fontPtr) {
                    const QFontMetricsF fm(*reinterpret_cast<QFont *>(fontPtr));
                    const QString str = text.mid(it->start, it->length);
                    const qreal left = rect.left();
                    rect.setLeft(left + fm.horizontalAdvance(str.left(first)));
                    if (last < it->length)
                        rect.setRight(left + fm.horizontalAdvance(str.left(last)));
                }
            }
            // merge neighbors so that overlapping edges aren't blended twice
            if (!res.isEmpty() && qAbs(res.last().top() - rect.top()) < 1 && qAbs(res.last().bottom() - rect.bottom()) < 1
                    && rect.left() >= res.last().left() && rect.left() - res.last().right() < 2) {
                res.last().setRight(qMax(res.last().right(), rect.right()));
            } else {
                res << rect;
            }
        }
        return res;
    }

    static QRegularExpression expression(const QString &what, const QTextDocument::FindFlags flags)
    {
        QString term = QRegularExpression::escape(what);
        // a line which is wrapped in the source is still one line on the screen
        term.replace(QLatin1String("\\ "), QLatin1String("\\s+"));
        if (flags & QTextDocument::FindWholeWords)
            term = QStringLiteral("\\b%1\\b").arg(term);
        return QRegularExpression(term, (flags & QTextDocument::FindCaseSensitively) ?
                                      QRegularExpression::UseUnicodePropertiesOption :
                                      QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
    }

    void updateHighlight()
    {
        highlight.clear();
        if (highlightedText.isEmpty())
            return;
        auto it = expression(highlightedText, highlightFlags).globalMatch(text);
        while (it.hasNext()) {
            const auto match = it.next();
            highlight += rectsFor(match.capturedStart(), match.capturedEnd());
        }
    }

    const Leaf *leafAt(const QPointF &pos) const
    {
        for (const auto &leaf : leaves) {
            if (leaf.visible && leaf.rect.contains(pos))
                return &leaf;
        }
        return nullptr;
    }

    QUrl resolve(const char *url) const
    {
        return container.base.resolveUrl(QString::fromUtf8(url), container.base.m_baseUrl);
    }

    QUrl hrefOf(litehtml::element::ptr element) const
    {
        for (; element; element = element->parent()) {
            if (element->tag() != litehtml::_a_)
                continue;
            if (const char *href = element->get_attr("href"))
                return resolve(href);
        }
        return QUrl();
    }
};

HtmlDocument::HtmlDocument(QPaintDevice *paintDevice)
    : d(new Private)
{
    auto &base = d->container.base;
    base.m_paintDevice = paintDevice;
    const QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    base.m_defaultFont = font;
    base.m_defaultFontFamilyName = font.family().toUtf8();
    base.m_dataCallback = [](const QUrl &) { return QByteArray(); };
    base.m_paletteCallback = [this]() { return d->palette; };
}

HtmlDocument::~HtmlDocument() = default;

void HtmlDocument::setResourceCallback(const ResourceCallback &callback)
{
    d->container.base.m_dataCallback = callback;
}

void HtmlDocument::setRepaintCallback(const RepaintCallback &callback)
{
    d->container.base.m_repaintCallback = callback;
}

void HtmlDocument::setPalette(const QPalette &palette)
{
    d->palette = palette;
}

bool HtmlDocument::isTooComplex(const QByteArray &utf8)
{
    // Even the parser is recursive when freeing its tree, so check at first whether it's safe to be called at all
    int unclosed = 0;
    for (int i = utf8.indexOf('<'); i != -1 && i + 1 < utf8.size(); i = utf8.indexOf('<', i + 1)) {
        const char next = utf8.at(i + 1);
        if (next == '/') {
            const char tag = i + 2 < utf8.size() ? utf8.at(i + 2) : '\0';
            const char afterTag = i + 3 < utf8.size() ? utf8.at(i + 3) : '\0';
            // Closing tags of those which aren't counted below. It's enough to check the common ones, the exact number doesn't matter.
            if ((tag == 'p' || tag == 'P') && afterTag == '>')
                continue;
            if ((tag == 't' || tag == 'T') && afterTag != 'a' && afterTag != 'A')
                continue;
            unclosed = qMax(0, unclosed - 1);
        } else if ((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z')) {
            // Skip those which never have any children, and those whose closing tag is optional
            static const QSet<QByteArray> harmless{
                "br", "img", "meta", "link", "hr", "input", "col", "area", "base", "wbr",
                "p", "li", "dt", "dd", "td", "th", "tr", "tbody", "thead", "tfoot", "option",
            };
            int end = i + 1;
            while (end < utf8.size() && end - i < 10 && isalnum(static_cast<unsigned char>(utf8.at(end))))
                ++end;
            if (harmless.contains(utf8.mid(i + 1, end - i - 1).toLower()))
                continue;
            if (++unclosed > maxUnclosedTags)
                return true;
        }
    }

    GumboOutput *output = gumbo_parse_with_options(&kGumboDefaultOptions, utf8.constData(), utf8.size());
    std::vector<std::pair<const GumboNode *, int>> pending;
    pending.emplace_back(output->root, 1);
    bool res = false;
    while (!pending.empty()) {
        const auto item = pending.back();
        pending.pop_back();
        if (item.second > maxTreeDepth) {
            res = true;
            break;
        }
        if (item.first->type != GUMBO_NODE_ELEMENT && item.first->type != GUMBO_NODE_TEMPLATE)
            continue;
        const GumboVector &children = item.first->v.element.children;
        const GumboAttribute *style = gumbo_get_attribute(&item.first->v.element.attributes, "style");
        if (style && isCssTooComplex(style->value)) {
            res = true;
            break;
        }
        if (item.first->v.element.tag == GUMBO_TAG_STYLE && children.length) {
            const auto node = static_cast<const GumboNode *>(children.data[0]);
            if ((node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE) && isCssTooComplex(node->v.text.text)) {
                res = true;
                break;
            }
        }
        for (unsigned int i = 0; i < children.length; ++i)
            pending.emplace_back(static_cast<const GumboNode *>(children.data[i]), item.second + 1);
    }
    gumbo_destroy_output(&kGumboDefaultOptions, output);
    return res;
}

void HtmlDocument::setHtml(const QString &html, const QString &userCss, const int width)
{
    d->source = html;
    // litehtml works with C strings
    d->source.remove(QChar(QChar::Null));
    d->userCss = userCss;
    d->container.base.m_animations.clear();
    d->container.base.m_pixmaps.clear();
    d->setViewportWidth(width);
    d->selectionFrom = d->selectionTo = 0;
    d->build();
}

void HtmlDocument::reloadImage(const QUrl &url)
{
    auto &base = d->container.base;
    if (!base.m_pixmaps.contains(url))
        return;
    base.m_pixmaps.remove(url);
    base.m_animations.erase(url);
    const QByteArray encoded = url.toEncoded();
    base.load_image(encoded.constData(), nullptr, true);
}

bool HtmlDocument::layout(const int width)
{
    auto &base = d->container.base;
    d->setViewportWidth(width);
    if (!base.m_document || !base.m_document->root())
        return true;
    for (const auto &item : base.m_animations)
        item.second->rects.clear();
    // This also updates the styles, but it forgets about things like <table width="..."> while doing so. Start again.
    if (base.m_document->media_changed())
        d->build();
    try {
        base.m_document->set_max_render_calls(maxRenderCalls);
        base.m_document->render(width);
    } catch (const litehtml::layout_too_complex &) {
        d->clear();
        return false;
    }
    for (auto &leaf : d->leaves) {
        if (leaf.visible)
            leaf.rect = toRectF(leaf.element->get_placement());
    }
    for (auto &anchor : d->blockAnchors)
        anchor.rect = toRectF(anchor.element->get_placement());
    d->selection = d->rectsFor(d->selectionFrom, d->selectionTo);
    d->updateHighlight();
    return true;
}

QSize HtmlDocument::size() const
{
    if (!d->doc())
        return QSize();
    return QSize(qBound(0, static_cast<int>(std::ceil(qMin<double>(maxDimension, d->doc()->width()))), maxDimension),
                 qBound(0, static_cast<int>(std::ceil(qMin<double>(maxDimension, d->doc()->height()))), maxDimension));
}

void HtmlDocument::draw(QPainter *painter, const QRect &clip)
{
    if (!d->doc())
        return;
    painter->save();
    painter->setClipRect(clip, Qt::IntersectClip);
    painter->save();
    d->container.painter = painter;
    d->container.clipDepth = 0;
    const litehtml::position clipRect(clip.x(), clip.y(), clip.width(), clip.height());
    d->doc()->draw(reinterpret_cast<litehtml::uint_ptr>(painter), 0, 0, &clipRect);
    while (d->container.clipDepth)
        d->container.del_clip();
    d->container.painter = nullptr;
    painter->restore();

    // Tell the user that there's something missing
    for (const auto &leaf : d->leaves) {
        if (!leaf.isImage || leaf.rect.width() < 16 || leaf.rect.height() < 12 || !leaf.rect.intersects(clip))
            continue;
        const char *src = leaf.element->get_attr("src");
        if (src && !d->container.base.m_pixmaps.value(d->resolve(src)).isNull())
            continue;
        painter->save();
        painter->setClipRect(leaf.rect, Qt::IntersectClip);
        painter->setPen(QColor(0x80, 0x80, 0x80));
        painter->drawRect(leaf.rect.adjusted(0.5, 0.5, -0.5, -0.5));
        if (const char *alt = leaf.element->get_attr("alt"))
            painter->drawText(leaf.rect.adjusted(3, 3, -3, -3), Qt::AlignCenter | Qt::TextWordWrap, QString::fromUtf8(alt));
        painter->restore();
    }

    // These go on top of everything because the document is free to use any background
    QColor highlightColor(0xff, 0xd0, 0, 0x60);
    for (const auto &rect : std::as_const(d->highlight)) {
        if (rect.intersects(clip))
            painter->fillRect(rect, highlightColor);
    }
    QColor selectionColor = d->palette.color(QPalette::Active, QPalette::Highlight);
    selectionColor.setAlpha(0x70);
    for (const auto &rect : std::as_const(d->selection)) {
        if (rect.intersects(clip))
            painter->fillRect(rect, selectionColor);
    }
    painter->restore();
}

QString HtmlDocument::plainText() const
{
    return d->text;
}

QString HtmlDocument::selectedText() const
{
    return d->text.mid(d->selectionFrom, d->selectionTo - d->selectionFrom);
}

void HtmlDocument::setSelection(const int from, const int to)
{
    const int size = d->text.size();
    d->selectionFrom = qBound(0, qMin(from, to), size);
    d->selectionTo = qBound(0, qMax(from, to), size);
    d->selection = d->rectsFor(d->selectionFrom, d->selectionTo);
}

void HtmlDocument::selectAll()
{
    setSelection(0, d->text.size());
}

void HtmlDocument::selectWordAt(const QPoint &pos)
{
    const auto leaf = d->leafAt(pos);
    if (!leaf || !leaf->length)
        return;
    const int offset = textPositionAt(pos);
    // the longest chunk which makes sense; this prevents scanning of the whole document
    const int windowStart = qMax(0, offset - 500);
    const QString window = d->text.mid(windowStart, 1000);
    QTextBoundaryFinder finder(QTextBoundaryFinder::Word, window);
    finder.setPosition(offset - windowStart);
    int from = finder.isAtBoundary() ? finder.position() : finder.toPreviousBoundary();
    int to = finder.toNextBoundary();
    if (from == -1 || to == -1)
        return;
    if (window.mid(from, to - from).trimmed().isEmpty() && from > 0) {
        // clicked to the right half of the last character
        to = from;
        finder.setPosition(from);
        from = finder.toPreviousBoundary();
    }
    setSelection(windowStart + from, windowStart + to);
}

int HtmlDocument::textPositionAt(const QPoint &pos) const
{
    const Private::Leaf *best = nullptr;
    qreal bestDistance = 0;
    for (const auto &leaf : d->leaves) {
        if (!leaf.visible || !leaf.length || leaf.rect.isEmpty())
            continue;
        const qreal dy = pos.y() < leaf.rect.top() ? leaf.rect.top() - pos.y() : qMax(0.0, pos.y() - leaf.rect.bottom());
        const qreal dx = pos.x() < leaf.rect.left() ? leaf.rect.left() - pos.x() : qMax(0.0, pos.x() - leaf.rect.right());
        // being on the same line is far more important than the horizontal distance
        const qreal distance = dy * 10000 + dx;
        if (!best || distance < bestDistance) {
            best = &leaf;
            bestDistance = distance;
            if (distance == 0)
                break;
        }
    }
    if (!best)
        return 0;
    const auto fontPtr = best->element->css().get_font();
    if (!fontPtr || pos.x() <= best->rect.left())
        return best->start;
    if (pos.x() >= best->rect.right())
        return best->start + best->length;
    const QFontMetricsF fm(*reinterpret_cast<QFont *>(fontPtr));
    const QString str = d->text.mid(best->start, best->length);
    qreal previous = 0;
    for (int i = 0; i < str.size(); ++i) {
        const qreal width = fm.horizontalAdvance(str.left(i + 1));
        if (best->rect.left() + (width + previous) / 2 >= pos.x())
            return best->start + i;
        previous = width;
    }
    return best->start + best->length;
}

bool HtmlDocument::isTextAt(const QPoint &pos) const
{
    const auto leaf = d->leafAt(pos);
    return leaf && leaf->length;
}

bool HtmlDocument::find(const QString &what, const QTextDocument::FindFlags flags)
{
    if (what.isEmpty()) {
        setSelection(0, 0);
        return false;
    }
    const auto re = Private::expression(what, flags);
    QRegularExpressionMatch match;
    if (flags & QTextDocument::FindBackward) {
        // a negative offset has a special meaning in Qt
        if (d->selectionFrom > 0)
            (void) d->text.lastIndexOf(re, d->selectionFrom - 1, &match);
        if (!match.hasMatch())
            (void) d->text.lastIndexOf(re, -1, &match);
    } else {
        match = re.match(d->text, d->selectionTo);
        if (!match.hasMatch())
            match = re.match(d->text);
    }
    if (!match.hasMatch()) {
        setSelection(0, 0);
        return false;
    }
    setSelection(match.capturedStart(), match.capturedEnd());
    return true;
}

void HtmlDocument::setHighlight(const QString &what, const QTextDocument::FindFlags flags)
{
    d->highlightedText = what;
    d->highlightFlags = flags;
    d->updateHighlight();
}

QRect HtmlDocument::selectionRect() const
{
    QRectF res;
    for (const auto &rect : d->selection)
        res = res.united(rect);
    return res.toAlignedRect();
}

QUrl HtmlDocument::linkAt(const QPoint &pos) const
{
    if (const auto leaf = d->leafAt(pos)) {
        const QUrl url = d->hrefOf(leaf->element);
        if (!url.isEmpty())
            return url;
    }
    for (const auto &anchor : d->blockAnchors) {
        if (anchor.rect.contains(pos))
            return d->hrefOf(anchor.element);
    }
    return QUrl();
}

QUrl HtmlDocument::imageAt(const QPoint &pos) const
{
    const auto leaf = d->leafAt(pos);
    if (!leaf || !leaf->isImage)
        return QUrl();
    const char *src = leaf->element->get_attr("src");
    return src ? d->resolve(src) : QUrl();
}

bool HtmlDocument::toggleAnimationAt(const QPoint &pos)
{
    return !d->container.base.toggleAnimationAt(pos).isEmpty();
}

}
