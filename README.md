# Coro Gospel (VST3) - version 0.4

Crea un coro de soprano, alto, tenor y baritono a partir de una toma de voz sola.
No usa IA ni necesita internet al usarlo.

## Instalar (Windows)
Ejecuta `CoroGospel-Setup-0.4.0.exe` con FL Studio cerrado. Reemplaza la version anterior.
Windows puede mostrar SmartScreen porque el instalador no esta firmado.
Luego en FL: Options > Manage plugins > Find installed plugins.

## Uso basico
1. Agrega "Coro Gospel" como efecto en un canal del Mixer.
2. Carga la toma principal: una sola voz, seca, sin pista ni armonias.
3. Elige tonalidad y modo de la cancion.
4. Ajusta volumen o mute de cada seccion y pulsa CREAR CORO.
5. "Escuchar mezcla" suena todo; "Oir" suena una sola seccion.
6. Arrastra la mezcla, las pistas o el nombre de una seccion al Playlist, en el mismo punto
   donde empieza la toma. Usa la mezcla o las pistas, no ambas a la vez.
   Cada coro queda en su carpeta dentro de Documentos\Coro Gospel.
Si cambias un control, vuelve a pulsar CREAR CORO.

## Ambiente y ecualizacion
- Cercano: voz al frente, sala corta. Sala brillante: abierta. Sala oscura: lejos y con menos agudos.
- Para pistas sin efectos: ambiente Cercano o Sala brillante, Reverb 0, Brillo 0 y Corte graves 20.
Estos ajustes quedan grabados en la mezcla y en las pistas.

## Una toma real por seccion (lo que mas realismo da)
Pulsa "Cargar toma" en la seccion, o suelta el WAV sobre su fila. Esa seccion canta la toma
tal como fue grabada, multiplicada. Todas las tomas deben empezar en el mismo punto.
Graba solo a personas que autoricen el uso de su voz.

## Escribir las notas de cada voz
**Archivo .mid (camino mas simple):** "Cargar MIDI" o sueltalo sobre la ventana.
- Varias pistas con notas: la 1 es soprano, la 2 alto, la 3 tenor y la 4 baritono.
- Una sola pista con canales 1 a 4: S, A, T, B.
- Una sola pista y un canal: en cada acorde, la nota mas aguda va a soprano y baja en orden.
El segundo 0 del MIDI es el inicio de la toma.

**Grabar desde FL:** agrega un canal "MIDI Out", ponle el mismo Port que el "Input port" del plugin
(engranaje de la ventana del plugin), pulsa "Grabar MIDI" y dale Play desde donde empieza la toma.
Al parar, las notas quedan asignadas.

Un hueco escrito de mas de 0,35 s es silencio en esa seccion. Una seccion sin notas usa la armonia
automatica. "Borrar notas" vuelve todo a automatico.

## Limites
- Con una sola toma, los timbres se derivan de esa voz: no son cantantes distintos.
- La armonia automatica usa acordes basicos de una tonalidad; para acordes de paso, escribe el MIDI.
- Las tomas y notas no se guardan dentro del proyecto de FL; los controles y el WAV si.
- Maximo 5 minutos por toma.
- JUCE tiene su propia licencia: revisala antes de vender o distribuir.

## Compilar y probar
    cmake -B build -A x64
    cmake --build build --config Release
    g++ -std=c++17 -O3 tests/test_engine.cpp -o prueba && ./prueba
Prueba del plugin completo: agrega `-DCORO_TESTS=ON` y ejecuta CoroTest.
GitHub Actions compila el plugin y el instalador en cada cambio.
