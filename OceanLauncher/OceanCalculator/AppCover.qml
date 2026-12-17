import OpenWave.Cover 1.0

ApplicationCover {
    required property var app
    readonly property string expression: app.calculator.expression
    readonly property string secondary: app.calculator.secondary
    readonly property bool finished: secondary.endsWith("=")
    readonly property bool preview: secondary.length > 0 && !finished

    window: app
    style: ApplicationCover.List
    accent: "#d85206"
    headline: preview ? secondary : expression || "0"
    detail: app.calculator.error || (preview ? expression : secondary)
    lines: app.calculator.history.slice(finished ? 1 : 0, finished ? 9 : 8)
        .map(entry => ({text: entry.expression, value: entry.result}))
}
