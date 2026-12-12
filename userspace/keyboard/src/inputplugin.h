/*
    SPDX-FileCopyrightText: 2024 Aleix Pol i Gonzalez <aleixpol@kde.org>
    SPDX-FileCopyrightText: 2024 David Edmundson <davidedmundson@kde.org>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QObject>
#include <memory>

class InputMethod;
class InputMethodContext;

class InputPlugin : public QObject
{
    Q_OBJECT
public:
    explicit InputPlugin(InputMethod *inputMethod);
    ~InputPlugin();

    enum ContentHint {
        content_hint_none = 0x0,
        content_hint_default = 0x7,
        content_hint_password = 0xc0,
        content_hint_auto_completion = 0x1,
        content_hint_auto_correction = 0x2,
        content_hint_auto_capitalization = 0x4,
        content_hint_lowercase = 0x8,
        content_hint_uppercase = 0x10,
        content_hint_titlecase = 0x20,
        content_hint_hidden_text = 0x40,
        content_hint_sensitive_data = 0x80,
        content_hint_latin = 0x100,
        content_hint_multiline = 0x200,
    };
    Q_ENUM(ContentHint)

    enum ContentPurpose {
        content_purpose_normal = 0,
        content_purpose_alpha = 1,
        content_purpose_digits = 2,
        content_purpose_number = 3,
        content_purpose_phone = 4,
        content_purpose_url = 5,
        content_purpose_email = 6,
        content_purpose_name = 7,
        content_purpose_password = 8,
        content_purpose_date = 9,
        content_purpose_time = 10,
        content_purpose_datetime = 11,
        content_purpose_terminal = 12,
    };
    Q_ENUM(ContentPurpose)

    void setPreEditString(const QString &text);
    void moveCursor(int cusorPosition, int anchorPosition);
    void setPreEditCursor(int cursorPosition);
    void setPreEditStyle(int startPosition, int length, int style);
    void deleteSurroundingText(int cursorPos, int length);
    void commit(const QString &text);

    enum KeyState {
        Released = 0,
        Pressed = 1
    };
    void keysym(uint timestamp, uint sym, KeyState state, uint modifiers);

    ContentHint contentHint() const;
    ContentPurpose contentPurpose() const;
    uint32_t cursorPos() const;
    uint32_t anchorPos() const;
    QString surroundingText() const;
    bool hasContext() const
    {
        return m_context.get();
    }

Q_SIGNALS:
    void contextChanged();
    void surroundingTextChanged();
    void cursorChanged();
    void contentTypeChanged();
    void receivedCommit();
    void resetRequested();

private:
    std::shared_ptr<InputMethodContext> m_context = nullptr;
};
