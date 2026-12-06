#include "ui/petwindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    //给整个 Qt 程序登记一个全局的“组织名”和“软件名”
    QCoreApplication::setOrganizationName(QStringLiteral("QtPet"));
    QCoreApplication::setApplicationName(QStringLiteral("QtPet"));
    PetWindow w;
    w.show();
    return QApplication::exec();
}
