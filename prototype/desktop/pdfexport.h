#pragma once

#include "paper.h"

class PdfExport {
public:
    static bool write(const Notebook &notebook, const QString &path, QString *error = nullptr);
};
