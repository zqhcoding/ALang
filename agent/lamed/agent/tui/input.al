function ReadLine(maxWidth) {
    if maxWidth != void && maxWidth > 0 {
        return readLine(maxWidth)
    }
    return readLine()
}
