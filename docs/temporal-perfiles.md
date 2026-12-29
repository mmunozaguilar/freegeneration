# Perfiles y ahorro

El consumo eléctrico no se ha medido. Los umbrales son provisionales.

## Ajustes por juego

| FG_BALANCE | Comportamiento |
|---|---|
| 0 | Manual, predeterminado. |
| 1 | Tras 12 intervalos, activa Rendimiento por encima de 320 megapíxeles generados por segundo y lo desactiva por debajo de 240. |
| 2 | Fuerza Rendimiento y limita la resolución del flujo a un máximo del 37,5 % por eje. |

La estimación usa los píxeles de entrada, los FPS reales y el número de cuadros generados por intervalo. No mide ocupación de GPU. Si se fuerza Rendimiento, tiene prioridad. Ahorro conserva el valor de detalle del perfil. En Linux se elige en «Uso de GPU» y en Windows junto a «Forzar rendimiento».
