                    if (ESPBoxV1 && !IsTeam) {
                        // ... (Full ESPBoxV1 drawing logic from your new block) ...
                        // Ensure 'boxColor' variable is defined if used, or replace with boxColornormalv1 directly
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        // ... (rest of ESPBoxV1)
                        ImU32 boxColorToUse_v1;
                        if (RgbMode) { /* ... RGB logic ... */ boxColorToUse_v1 = IM_COL32_WHITE; /*placeholder*/ }
                        else { boxColorToUse_v1 = isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(boxColornormalv1); }
                        vList->AddRect(ImVec2(XBox, YBox), ImVec2(XBox + CornerWidth, YBox + CornerHeight + 20.0f), boxColorToUse_v1, 0.0f, ImDrawFlags_None, 1.5f);

                    }
                    if (ESPBoxV2 && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;

                        float lineLengthH = WBox * 0.30f;
                        float lineLengthV = HBox * 0.35f;
                        float thickness = 2.0f;

                        float shadowPad = 2.0f;
                        float shadowThickness = 10.0f;
                        ImVec2 shadowOffset = ImVec2(1.5f, 1.5f);

                        ImU32 boxColorx = ImGui::ColorConvertFloat4ToU32(boxColornormalv2);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            boxColorx = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                            boxColor = ImVec4(red, green, blue, 1.0f);
                        }
                        else {
                            boxColorx = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(boxColornormalv2);
                        }

                        auto AddShadowLineH = [&](float x, float y, float len) {
                            float shadowYMin = y - (shadowPad + thickness) / 2.0f;
                            float shadowYMax = y + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(x - shadowPad / 2.0f, shadowYMin),
                                ImVec2(x + len + shadowPad / 2.0f, shadowYMax),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x + len, y), boxColorx, thickness);
                            };

                        auto AddShadowLineV = [&](float x, float y, float len) {
                            float shadowXMin = x - (shadowPad + thickness) / 2.0f;
                            float shadowXMax = x + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(shadowXMin, y - shadowPad / 2.0f),
                                ImVec2(shadowXMax, y + len + shadowPad / 2.0f),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x, y + len), boxColorx, thickness);
                            };

                        AddShadowLineH(XBox, YBox, lineLengthH);
                        AddShadowLineV(XBox, YBox, lineLengthV);

                        AddShadowLineH(XBox + WBox - lineLengthH, YBox, lineLengthH);
                        AddShadowLineV(XBox + WBox, YBox, lineLengthV);

                        AddShadowLineV(XBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox, YBox + HBox, lineLengthH);

                        AddShadowLineV(XBox + WBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox + WBox - lineLengthH, YBox + HBox, lineLengthH);
                    }
                    if (ESPLine && !IsTeam) {
                        ImVec2 startPoint;
                        switch (lineType) {
                        case 0: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        case 1: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight / 2)); break;
                        case 2: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight - 20)); break;
                        default: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        }

                        ImVec2 endPoint = ImVec2(x + bottomScreenPosLine.x, y + bottomScreenPosLine.y);

                        ImU32 lineColor;
                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            lineColor = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                        }
                        else {
                            lineColor = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(lineColorEnemy);
                        }


                        if (lineType1 == 0) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);
                            for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                vList->AddLine(startPoint, enemyPos,
                                    ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                    thickness);
                            }
                            vList->AddLine(startPoint, enemyPos, lineColor, EsplineWidth);
                        }

                        else if (lineType1 == 1) {

                            ImVec2 control1 = ImVec2(startPoint.x, (startPoint.y + endPoint.y) / 2 - 50);
                            ImVec2 control2 = ImVec2(endPoint.x, (startPoint.y + endPoint.y) / 2 + 50);
                            const int segments = 50;
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;

                            for (int i = 0; i < segments; i++) {
                                float t1 = float(i) / segments;
                                float t2 = float(i + 1) / segments;
                                ImVec2 p1 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t1);
                                ImVec2 p2 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t2);

                                float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1)));
                                float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 4.0 * M_PI / 3.0));

                                ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                                vList->AddLine(p1, p2, color, EsplineWidth);
                            }
                        }

                        else if (lineType1 == 2) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);

                            const int segments = 15;
                            float amplitude = 15.0f;

                            for (int j = 0; j < segments; j++) {
                                float t1 = float(j) / segments;
                                float t2 = float(j + 1) / segments;

                                ImVec2 p1(startPoint.x + t1 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t1 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? amplitude : -amplitude));
                                ImVec2 p2(startPoint.x + t2 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t2 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? -amplitude : amplitude));

                                ImU32 lineColor = RgbMode ?
                                    ImGui::ColorConvertFloat4ToU32(ImVec4(
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime())),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 2.0 * 3.14159265 / 3.0)),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 4.0 * 3.14159265 / 3.0)),
                                        1.0f)) :
                                    (isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(lineColorEnemy));

                                for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                    vList->AddLine(p1, p2,
                                        ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                        thickness);
                                }

                                vList->AddLine(p1, p2, lineColor, EsplineWidth);
                            }
                        }
                    }
                    if (ESPBones && !IsTeam) {
                        ImU32 boneColor;

                        if (isKnocked) {
                            boneColor = IM_COL32(255, 0, 0, 255);
                        }
                        else if (RgbMode) {
                            auto getRGBColor = [&](float offset) -> ImU32 {
                                double time = getCurrentTime();
                                float frequency = rgbSpeed;
                                float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 4.0 * M_PI / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, 255);
                                };

                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, getRGBColor(0.1f), 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), getRGBColor(0.2f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), getRGBColor(0.3f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), getRGBColor(0.4f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), getRGBColor(0.5f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), getRGBColor(0.6f), boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), getRGBColor(0.7f), boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), getRGBColor(0.8f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), getRGBColor(0.9f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), getRGBColor(1.0f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), getRGBColor(1.1f), boneThickness);
                            }
                        }
                        else {
                            boneColor = ImGui::GetColorU32(bonesColor);
                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, boneColor, 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), boneColor, boneThickness);
                            }
                        }
                    }
                    if (ESPBoxFILLED && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;
                        float rounding = 0.0f;

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, alpha);
                                };

                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), getRGBColor(0.2f, 80), rounding, ImDrawFlags_RoundCornersNone);
                        }
                        else {
                            ImVec4 currentColor = isVisible ? boxColorFilled : boxColorFilled;
                            ImU32 boxFillColor = IM_COL32(currentColor.x * 255, currentColor.y * 255, currentColor.z * 255, 50);
                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), boxFillColor, rounding, ImDrawFlags_RoundCornersNone);
                        }
                    }
                    if (ESPInfo && !IsTeam) {
                        std::string strEspNameScan = "[BOT]";

                        uintptr_t nameAddr = 0;
                        if (ReadZ(entity + Player_Name, nameAddr) && nameAddr) {
                            int nameLen = 0;
                            if (ReadZ(nameAddr + StrLenOff(), nameLen) && nameLen > 0 && nameLen < 256) {
                                std::string nm = ReadStringZ2(nameAddr + StrCharsOff(), nameLen);
                                if (!nm.empty()) strEspNameScan = nm; // keep [BOT] when the read fails
                            }
                        }

                        ImVec2 nameTextSize(0.0f, 0.0f);
                        float nameFontHeight = 0.0f;

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            nameTextSize.x += charSize.x;
                            nameFontHeight = ImMax(nameFontHeight, charSize.y);

                            i += char_len;
                        }
                        nameTextSize.y = nameFontHeight;

                        std::string distStr = std::to_string(static_cast<int>(DistanceA)) + "m";
                        ImVec2 distTextSize(0.0f, 0.0f);
                        float distFontHeight = 0.0f;

                        for (size_t i = 0; i < distStr.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, distStr.c_str() + i, distStr.c_str() + distStr.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, distStr.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            distTextSize.x += charSize.x;
                            distFontHeight = ImMax(distFontHeight, charSize.y);

                            i += char_len;
                        }
                        distTextSize.y = distFontHeight;

                        float circleDiameter = 10.0f * 2;
                        float paddingLeft = 10.0f;
                        float paddingRight = 25.0f;
                        float distanceRightMargin = 5.0f;
                        float barHeight = 3.0f;
                        float bgHeight = 18.0f;

                        float barWidth = circleDiameter + paddingLeft + nameTextSize.x + paddingRight + distTextSize.x + distanceRightMargin;

                        float barX = PlayerPosHead.X - (barWidth / 2.0f);
                        float barY = PlayerPosHead.Y - bgHeight - 4.0f;

                        float healthPercentage = 1.0f; // ref: unreadable/out-of-range -> 1.0
                        if (hpOk && EspHealthInt >= 0 && EspHealthInt < 1000)
                            healthPercentage = (EspHealthInt < 231) ? (EspHealthInt / 200.0f) : (EspHealthInt / 500.0f);
                        float filledWidth = barWidth * healthPercentage;

                        ImVec4 colorSalud = ImLerp(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), ImVec4(healthcolor), healthPercentage);
                        ImU32 colorSaludU32 = ImGui::ColorConvertFloat4ToU32(colorSalud);

                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + bgHeight), IM_COL32(0, 0, 0, 192), 2.0f);

                        vList->AddShadowRect(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 20.f, ImVec2(0, 0), 0, 5.f);
                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 2.0f);

                        ImVec2 circleCenter = ImVec2(barX + 9, barY + bgHeight / 2.0f + 1.5f);
                        vList->AddCircleFilled(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32);
                        vList->AddShadowCircle(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32, 30.f, ImVec2(0, 0), 0, 20);

                        float textX = barX + circleDiameter + paddingLeft;
                        float textY = barY + (bgHeight - nameTextSize.y) / 2.0f + 3.0f;
                        ImVec2 cursor(textX, textY - 2.0f);

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);
                            ImGui::PushFont(font);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);

                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);
                            vList->AddText(cursor, ImGui::GetColorU32(nameColor), utf8_char);
                            cursor.x += charSize.x;

                            ImGui::PopFont();
                            i += char_len;
                        }

                        ImVec2 distancePosition(barX + barWidth - distTextSize.x - distanceRightMargin, barY + 3.0f);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(static_cast<int>(red * 255), static_cast<int>(green * 255), static_cast<int>(blue * 255), alpha);
                                };

                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, getRGBColor(0.3f, 255), distStr.c_str());
                            ImGui::PopFont();
                        }
                        else {
                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, ImGui::GetColorU32(distanciaColor), distStr.c_str());
                            ImGui::PopFont();
                        }

                        // v171r: the "HP 100" number under the bar was removed on request;
                        // only the KNOCKED tag stays.
                        if (isKnocked) {
                            ImGui::PushFont(font::second_font);
                            const char* st = "KNOCKED";
                            ImVec2 stSz = ImGui::CalcTextSize(st);
                            vList->AddText(ImVec2(PlayerPosHead.X - stSz.x * 0.5f, barY - stSz.y - 1.0f), IM_COL32(255, 70, 70, 255), st);
                            ImGui::PopFont();
                        }
                    }

                    vList->PopClipRect();
