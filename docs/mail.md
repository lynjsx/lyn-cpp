# Mail

```cpp
// @Job("welcome_mail")
void welcome_mail(const lyn::Json& payload) {
    const auto text = "Hello " + payload.str("name") + ",\n\nGlad you're here.";
    if (!lyn::Mailer::send(payload.str("email"), "Welcome", text)) throw std::runtime_error("The mail wasn't sent");
}

// @Endpoint("POST", "/api/welcome")
// @RateLimit(5, 300)
void api_welcome(const lyn::Request& request) {
    lyn::Queue::push("welcome_mail", lyn::Json::object({{"email", request.body().str("email")}, {"name", "Ann"}}));
}
```

In a job a mail that fails is tried again, and no visitor waits for the mail server.

## Where it goes

| `MAIL_DRIVER` | |
|---|---|
| `log` | the file `.lyn-cache/mail.log`; the default in development |
| `smtp` | a relay |
| `fake` | nowhere; `lyn::Mailer::sent()` lists them, for tests |
| `none` | nowhere, and `send` is false; the default in production |

```ini
MAIL_DRIVER=smtp
MAIL_FROM=shop@example.com
SMTP_HOST=127.0.0.1
SMTP_PORT=25
```

There is no TLS and no sign-in to the mail server. Use a relay on this computer or network, such as Postfix, that sends it on.

A fourth value `true` sends HTML instead of plain text, and a fifth names another sender. An address or subject with a line break
in it is refused.

While developing, [Studio](studio.md#activity) shows the last mails under **Activity**, also those that failed.
