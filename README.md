# Coro Gospel (VST3) - version 0.1

Crea un coro a partir de UNA toma de voz sola. No usa IA ni necesita internet al usarlo.

## Compilar en Windows
1. Instala Visual Studio Community con "Desarrollo para el escritorio con C++"
   (revisa que tu caso cumpla su licencia gratuita).
2. Instala Git y CMake (agrega CMake al PATH).
3. Descomprime esta carpeta, abre una terminal dentro y ejecuta:

       cmake -B build -A x64
       cmake --build build --config Release

   La primera vez descarga JUCE y tarda varios minutos.
4. Copia la carpeta `build\CoroGospel_artefacts\Release\VST3\Coro Gospel.vst3`
   en `C:\Program Files\Common Files\VST3\`.

Alternativa sin instalar herramientas: sube el contenido de la carpeta (incluida `.github`)
a un repositorio de GitHub. La receta `.github/workflows/windows.yml` intenta compilar
el VST3 (pestana Actions, descargar artefacto). Aun no se ha ejecutado.
Revisa los limites gratuitos de Actions de tu cuenta.

## Usar en FL Studio
1. Options > Manage plugins > Find installed plugins.
2. En un canal del Mixer, agrega "Coro Gospel" como efecto.
3. Carga o suelta una toma WAV (voz sola y seca, sin pista).
4. Elige la tonalidad y el modo de la cancion, y pulsa CREAR CORO.
5. Pulsa Escuchar, o arrastra el recuadro al Playlist. El WAV queda en Documentos\Coro Gospel.
   Pon el coro en el mismo punto donde empieza tu toma.

## Limites de esta version
- Suena a voces dobladas y armonizadas; no son cantantes distintos.
- Las armonias siguen una sola escala mayor o menor natural; no hace acordes de paso
  ni acordes prestados.
- La toma cargada no se guarda dentro del proyecto de FL; el WAV creado queda en disco.
- Maximo 5 minutos por toma.
- JUCE tiene su propia licencia (revisala antes de vender o distribuir el plugin).

## Pruebas del motor
    g++ -std=c++17 -O3 tests/test_engine.cpp -o prueba
    ./prueba

## Instalador (Setup.exe)
Al subir el proyecto a GitHub, la receta `.github/workflows/windows.yml` compila el plugin y,
con Inno Setup (`installer/CoroGospelSetup.iss`), genera `CoroGospel-Setup-0.1.0.exe`.
Se descarga en la pestana Actions > ultima ejecucion > Artifacts > CoroGospel-Setup.
Instala el plugin en `C:\Program Files\Common Files\VST3`. Todavia no se ha ejecutado ni probado.
Windows puede mostrar el aviso "SmartScreen" porque el instalador no esta firmado.
