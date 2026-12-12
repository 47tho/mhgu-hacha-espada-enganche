# Enganche del hacha espada con la descarga elemental (MHGU)

Plugin de Forge para **Monster Hunter Generations Ultimate 1.4.0** que hace que el **hacha espada** se enganche al monstruo durante la **descarga elemental**, al estilo de Monster Hunter Rise. Probado en MHGURecomp 0.21.6 (PC) con Forge 2.0.

## Qué hace

- Cuando la estocada de la descarga elemental conecta con un monstruo grande, el cazador **se cuelga de la parte golpeada**. Para ello usa las cápsulas de colisión del propio juego, que se mueven con la animación del monstruo.
- Mientras dura el bucle de la descarga, **sigue a esa parte** aunque el monstruo camine, gire o salte.
- La **explosión final sale estando colgado**. Después el cazador se suelta, cae y aterriza con normalidad.
- **Supercoraza mientras está colgado**: los golpes del monstruo le quitan vida, pero no lo sueltan. Se puede desactivar.
- La animación es la de MHGU. No añade animaciones de Rise.

## Instalar (MHGURecomp)

1. Necesitas [Forge](https://github.com/Fexty12573/forge) instalado como mod del recomp (carpeta `mods\forge`).
2. Descarga `SALatch_v1.0.0.zip` del [último release](../../releases/latest) y copia la carpeta `SALatch` dentro de la carpeta `mods` del recomp.
3. Comprueba que en `mods\load_order.txt` aparecen `forge` y `SALatch` sin `# off:` delante.
4. Reinicia el juego. En el menú de Forge (tecla Insert) debe aparecer «SA Latch v1.0».

Para desinstalarlo, pon `# off: SALatch` en `mods\load_order.txt` o borra la carpeta. Tu partida no se modifica.

## Controles

Los de siempre. Con el hacha espada en modo espada, haz la descarga elemental (mando Xbox con botones por posición: Y+B; en Switch: X+A) contra un monstruo y mantén la descarga.

## Opciones

En `SALatch\romfs\nativeNX\plugins\sa_latch.ini`. Después de cambiarlas, reinicia el juego.

| Opción | Por defecto | Qué hace |
|---|---|---|
| `Activado` | 1 | 0 = el plugin no hace nada |
| `Supercoraza` | 1 | 0 = un golpe del monstruo te suelta |
| `FotogramasExplosion` | 36 | Fotogramas que sigues colgado durante la explosión final |
| `Separacion` | 25 | Distancia a la superficie del monstruo (100 = 1 m). Súbela si te ves metido dentro |
| `AlturaManos` | 110 | Altura de las manos sobre los pies respecto al punto donde clavas el arma |
| `DistanciaMaxParte` | 120 | Si la parte golpeada queda más lejos de tus manos, te enganchas a la parte más cercana |
| `Registro` | 0 | 1 = escribe en `log.txt` los datos de cada enganche |

## Compatibilidad

- Requiere el ejecutable de **MHGU 1.4.0**. Si no lo reconoce, se desactiva solo y lo avisa en `log.txt`.
- Funciona junto con otros plugins de Forge que enganchen las mismas funciones, porque Forge encadena los ganchos. Probado con damage-numbers, MHGU-DPS-Meter, Better Monster Information, MapAssist, Purple-lib y otros.
- Solo actúa sobre el cazador local con hacha espada. En línea no está probado.
- En emulador o Switch no está probado. El plugin es un `.nro` de 32 bits estándar de Forge.

## Compilar

Hace falta `arm-none-eabi-gcc` (probado con xPack GNU Arm Embedded GCC 15.2.1) y Python 3. El script solo usa la biblioteca estándar.

```
set ARM_CC=C:\ruta\a\arm-none-eabi-gcc.exe
python build.py
```

El resultado queda en `build\sa_latch.nro`. El script comprueba que el plugin solo importa las funciones esperadas de Forge (`forge_mem_getMainTextAddr`, `forge_hook_create`, `forge_log`) y `fopen`, `fread` y `fclose` para leer el `.ini`.

### Cómo funciona

| Dirección (main+) | Uso |
|---|---|
| `0x2AB670` | Cambio de acción del cazador: detecta la estocada y, mientras está colgado, bloquea los cambios a caída (grupo 4) y a reacción por golpe (grupo 64) |
| `0x176AD0` | Golpe dado por el cazador: detecta que la estocada (acción 16:20) conectó y con qué parte |
| `0x021A90` | Actualización de la cámara, que se ejecuta después de mover a los actores: ahí se recoloca al cazador para que no haya retraso |
| `0x0710B0` / `0x16DE70` | Cápsulas de colisión del monstruo y su posición en el mundo |

Acciones de la descarga elemental: `16:20` estocada → `16:22` / `16:46` bucle → `16:10` explosión (`16:23` si termina en el aire).

## Créditos

- [Forge](https://github.com/Fexty12573/forge), de Fexty12573 (MIT): cargador de plugins. `link/switch32.ld` procede de Forge; su licencia está en `link/LICENSE-forge.txt`.
- Las direcciones del juego (cápsulas del monstruo, golpes del cazador, cámara) se aprendieron estudiando [MHGU-Wyvern-Riding](https://github.com/Akumi-xu/MHGU-Wyvern-Riding), de Akumi-xu. No se ha copiado su código.

---

**English:** Forge plugin for MHGU 1.4.0 (tested on MHGURecomp 0.21.6). When the Switch Axe Elemental Discharge thrust hits a large monster, the hunter latches onto the hit body part, Rise style. They follow it through the discharge loop and finisher, then drop and land normally. Super armor applies while latched. Options are in `sa_latch.ini`.
