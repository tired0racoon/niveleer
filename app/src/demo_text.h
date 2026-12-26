// Captions and names of the teapot demos. They are written in Russian in the
// demo code; in any other interface language the English text below is shown,
// so the recordings and screenshots match the language of the UI.
// SPDX-License-Identifier: MIT
#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QString>
#include <QVariant>

namespace modeler::app {

inline QString demoText(const char* russian) {
    const QString ru = QString::fromUtf8(russian);
    if (qApp && qApp->property("niveleerLanguage").toString() == QLatin1String("ru")) return ru;
    static const QHash<QString, QString> en = [] {
        QHash<QString, QString> m;
        auto add = [&](const char* r, const char* e) { m.insert(QString::fromUtf8(r), QString::fromUtf8(e)); };
        // Teapot 1: primitives
        add("Чайник из примитивов: только сфера, цилиндр, параллелепипед, булевы операции, разделение и скругление",
            "A teapot from primitives: only a sphere, cylinders, boxes, booleans, split and fillet");
        add("1. Корпус — сфера. Тянем стрелку радиуса, затем вводим точное значение",
            "1. The pot is a sphere. Drag the radius arrow, then type the exact value");
        add("2. Плоское дно: параллелепипед под сферой и вычитание (Combine → Cut)",
            "2. A flat bottom: a box under the sphere, subtracted (Combine → Cut)");
        add("3. Носик — цилиндр с наклонной осью (0.8, 0, 0.6). Конуса нет, поэтому носик прямой",
            "3. The spout is a cylinder on a tilted axis (0.8, 0, 0.6). There is no cone, so the spout is straight");
        add("4. Ручка — кольцо: цилиндр R22 минус цилиндр R15 (тора нет)",
            "4. The handle is a ring: cylinder R22 minus cylinder R15 (there is no torus)");
        add("Скругляем рёбра кольца, чтобы ручку было приятно держать (Fillet R2)",
            "Round the ring's edges so the handle is pleasant to hold (Fillet R2)");
        add("5. Полость: внутренняя сфера R36 ∩ параллелепипед выше дна (толщина дна 3 мм)",
            "5. The cavity: inner sphere R36 ∩ a box above the bottom (3 mm bottom)");
        add("Вычитаем полость из корпуса — стенки 4 мм, внутренняя часть носика и ручки исчезает",
            "Subtract the cavity from the pot: 4 mm walls, the inner ends of the spout and handle disappear");
        add("6. Канал носика: цилиндр R4 по той же оси, от полости наружу — вычитание",
            "6. The spout channel: a cylinder R4 on the same axis, from the cavity out, subtracted");
        add("7. Крышка: разделяем корпус плоскостью Z = 62 (Split Body) — верх становится отдельным телом",
            "7. The lid: split the pot with the plane Z = 62 (Split Body); the top becomes a separate body");
        add("Буртик крышки: кольцо R23.2/R21.5 входит в горловину (R23.8) с зазором 0.6 мм",
            "The lid's rim: a ring R23.2/R21.5 fits the neck (R23.8) with a 0.6 mm gap");
        add("Ручка крышки — маленькая сфера R7, объединяем с крышкой",
            "The lid's knob is a small sphere R7, joined to the lid");
        add("Готово: корпус и крышка — два отдельных тела", "Done: the pot and the lid are two separate bodies");
        add("Инструмента «переместить» нет — чтобы посмотреть детали отдельно, скрываем их в браузере",
            "To look at the parts separately, hide them in the browser");
        add("Разрез через носик (временный Split по плоскости Y = 0) — видно полость, канал и буртик",
            "A section through the spout (a temporary split at Y = 0) shows the cavity, the channel and the rim");
        add("Отменяем разрезы (Undo ×2) — в истории остаётся только чайник",
            "Undo the sections (Undo ×2): only the teapot stays in the history");
        add("Итог: %1 операций в истории — любую можно открыть и изменить задним числом",
            "Result: %1 steps in the history; any of them can be opened and changed later");
        // Teapot 2: sketches
        add("Чайник из эскизов: вращение, оболочка, лофт, сдвиг по пути. Все действия — мышью и через панели программы",
            "A teapot from sketches: revolve, shell, loft, sweep. Everything is done with the mouse and the panels");
        add("1. Эскиз на фронтальной плоскости XZ: половина профиля корпуса",
            "1. A sketch on the front plane XZ: half of the pot's profile");
        add("Линия дна от центра. Длина пока на глаз", "The bottom line from the centre. The length is rough for now");
        add("Сплайн боковой стенки: щелчки по точкам, двойной щелчок — конец",
            "A spline for the side wall: click the points, double-click to finish");
        add("Горловина и ось: линии замыкают контур — появляется профиль (голубая заливка)",
            "The neck and the axis: lines close the outline and a profile appears (blue fill)");
        add("Размер: щёлкаем линию дна и вводим 30 мм — точка и сплайн подтягиваются",
            "A dimension: click the bottom line and type 30 mm; the point and the spline follow");
        add("2. Вращение: профиль вокруг оси Z", "2. Revolve: the profile around the Z axis");
        add("3. Оболочка: открываем верхнюю грань, стенка 2.5 мм", "3. Shell: open the top face, 2.5 mm wall");
        add("4.%1 Сечение носика: эскиз на плоскости YZ со смещением %2 мм, две окружности с общим центром",
            "4.%1 A spout section: a sketch on the YZ plane offset by %2 mm, two concentric circles");
        add("Диаметр внешней окружности — размером", "The outer circle's diameter, as a dimension");
        add("5. Лофт носика: щёлкаем кольца по порядку (Ctrl добавляет), режим «Объединить»",
            "5. Loft the spout: click the rings in order (Ctrl adds), mode Join");
        add("Использованные эскизы скрываются сами. Для второго лофта включаем их флажками в браузере",
            "Used sketches hide themselves. For the second loft, tick them in the browser");
        add("6. Канал носика: второй лофт через внутренние круги, режим «Вырезать»",
            "6. The spout channel: a second loft through the inner circles, mode Cut");
        add("7. Ручка: путь — дуга по трём точкам на плоскости XZ, концы входят в стенку",
            "7. The handle: the path is a 3-point arc on the XZ plane, its ends go into the wall");
        add("Сечение ручки: окружность R5 на плоскости поперёк начала дуги (YZ, смещение −43.75 мм)",
            "The handle section: a circle R5 on a plane across the start of the arc (YZ, offset −43.75 mm)");
        add("Сдвиг по пути: профиль, затем дуга; режим «Объединить»", "Sweep: the profile, then the arc; mode Join");
        add("8. Крышка — отдельное тело: профиль с пояском, который входит в горловину",
            "8. The lid is a separate body: a profile with a band that fits the neck");
        add("Вращение крышки вокруг Z в режиме «Новое тело» — она не сливается с чайником",
            "Revolve the lid around Z in New Body mode, so it does not merge with the teapot");
        add("Имена тел", "Body names");
        add("Разрез (Вид → Сечение): стенки 2.5 мм, канал носика, сплошная ручка, крышка с пояском",
            "Section (View → Section): 2.5 mm walls, the spout channel, a solid handle, the lid with its band");
        add("Крышка снимается: перемещение тела стрелкой (потом отменим)",
            "The lid comes off: the body is moved with an arrow (undone later)");
        add("Итог: %1 операций в истории; любой эскиз можно открыть и поменять — модель пересчитается",
            "Result: %1 steps in the history; open and change any sketch and the model rebuilds");
        // Teapot 3: detailed
        add("Подробный чайник: параметры, эскизы со сплайнами, вращение, лофт, сдвиг по пути, оболочка, массивы, отверстия, скругления и фаски",
            "A detailed teapot: parameters, spline sketches, revolve, loft, sweep, shell, patterns, holes, fillets and chamfers");
        add("0. Параметры: толщина стенки корпуса — менять их можно потом, модель пересчитается",
            "0. Parameters: the wall thickness. Change it later and the model rebuilds");
        add("Параметры", "Parameters");
        add("1. Профиль корпуса на плоскости XZ: ножка-кольцо, сплайн «пузо», плечо, горловина",
            "1. The pot profile on the XZ plane: a ring foot, a spline belly, the shoulder, the neck");
        add("Профиль корпуса", "Pot profile");
        add("2. Вращение профиля вокруг Z — сплошной корпус", "2. Revolve the profile around Z: a solid pot");
        add("Корпус", "Pot");
        add("3. Носик: четыре кольца на плоскостях YZ со смещением, лофт через внешние окружности — отдельное тело",
            "3. The spout: four rings on offset YZ planes, lofted through the outer circles as a separate body");
        add("Сечение носика x=%1", "Spout section x=%1");
        add("Носик", "Spout");
        add("4. Ручка: путь — сплайн на XZ, сечение — замкнутый сплайн-овал, сдвиг по пути",
            "4. The handle: the path is a spline on XZ, the section a closed spline oval, swept");
        add("Путь ручки", "Handle path");
        add("Сечение ручки", "Handle section");
        add("Ручка", "Handle");
        add("5. Носик и ручку обрезаем по корпусу: «Вычитание» с сохранением инструмента",
            "5. Trim the spout and the handle by the pot: Cut, keeping the tool");
        add("Обрезать по корпусу", "Trim by the pot");
        add("6. Оболочка корпуса: открываем горловину, стенка = параметр wall",
            "6. Shell the pot: open the neck, wall = the wall parameter");
        add("Оболочка корпуса", "Pot shell");
        add("7. Объединение: корпус + носик + ручка — одно тело", "7. Join: pot + spout + handle become one body");
        add("Объединить", "Join");
        add("8. Канал носика: лофт через внутренние круги в режиме «Вырезать»",
            "8. The spout channel: a loft through the inner circles in Cut mode");
        add("Канал носика", "Spout channel");
        add("9. Ситечко: стержень, прямоугольный массив 3×2, вычитание из корпуса",
            "9. The strainer: a rod, a 3×2 rectangular pattern, subtracted from the pot");
        add("Стержень ситечка", "Strainer rod");
        add("Массив ситечка", "Strainer pattern");
        add("Отверстия ситечка", "Strainer holes");
        add("10. Срез кончика носика: эскиз на XZ и вырез «в обе стороны»",
            "10. Cut the spout tip: a sketch on XZ and a cut through both sides");
        add("Срез носика", "Spout tip cut");
        add("11. Детали: валик по краю горловины и бортик на «пузе» (вращение круга с объединением)",
            "11. Details: a bead on the neck and a rib on the belly (revolved circles, joined)");
        add("Валик горловины", "Neck bead");
        add("Бортик", "Rib");
        add("12. Канавка на ножке: вращение круга в режиме «Вырезать»", "12. A groove on the foot: a revolved circle in Cut mode");
        add("Канавка ножки", "Foot groove");
        add("13. Скругления и фаски: кромка ножки, стык ручки с корпусом",
            "13. Fillets and chamfers: the foot's edge, where the handle meets the pot");
        add("Фаска ножки", "Foot chamfer");
        add("Скругление стыка ручки R2", "Handle joint fillet R2");
        add("Скругление стыка ручки R1", "Handle joint fillet R1");
        add("Скругление стыка носика R2", "Spout joint fillet R2");
        add("Скругление стыка носика R1", "Spout joint fillet R1");
        add("14. Крышка — отдельное тело: тонкостенный профиль — юбка в горловину с зазором, фланец, купол, кнопка",
            "14. The lid is a separate body: a thin-walled profile with a skirt that fits the neck, a flange, a dome and a knob");
        add("Профиль крышки", "Lid profile");
        add("Крышка", "Lid");
        add("15. Паровое отверстие в куполе и скругление фланца крышки",
            "15. A steam hole in the dome and a fillet on the lid's flange");
        add("Паровое отверстие", "Steam hole");
        add("Скругление фланца", "Flange fillet");
        add("Разрез: стенка wall, полая крышка с юбкой, ситечко перед каналом носика, полая ножка",
            "Section: the wall, the hollow lid with its skirt, the strainer before the spout channel, the hollow foot");
        add("Крышка снята (перемещение, потом отменим)", "The lid is lifted (a move, undone later)");
        add("Поднять крышку", "Lift the lid");
        add("Итог: %1 операций в истории; параметры и эскизы можно менять — модель пересчитается",
            "Result: %1 steps in the history; change the parameters or sketches and the model rebuilds");
        add("Параметр wall = 4 мм: оболочка пересчитывается вместе со всем, что после неё",
            "Parameter wall = 4 mm: the shell rebuilds together with everything after it");
        return m;
    }();
    return en.value(ru, ru);
}

}  // namespace modeler::app
